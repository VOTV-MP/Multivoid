// coop/shots/shot_cue.cpp -- see coop/shots/shot_cue.h.

#include "coop/shots/shot_cue.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/peer_lag.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace coop::shots::cue {
namespace {

namespace PL = coop::net::peer_lag;
namespace R  = ue_wrap::reflection;
using coop::players::SlotMask;
using ue_wrap::FVector;

// The near list: a peer whose puppet is within this of the shot's origin is told of it. The host's own player is held to
// the same bound.
constexpr float kCueRangeCm = 40000.0f;

// The host's own slot, which the shooter of its own shots is.
constexpr uint8_t kHostSlot = 0;

// The first lines of a session of each kind are said; every one is counted (shot_counters.h).
constexpr uint32_t kSaidCap = 20;
uint32_t           g_sentSaid  = 0;
uint32_t           g_spentSaid = 0;

// The first host explosion born of a shot actor says whether its source resolved to a shot number.
bool g_ownSourceSaid = false;

std::atomic<coop::net::Session*> g_session{nullptr};

// The host's own sticky bombs and launcher rockets other than the RPG's that were cued and not yet spent, by shot number:
// the blast's birth seam closes one, and the fallback tick closes one whose registry entry went dead. A place for 16; a
// seventeenth drops the oldest, whose copy then ends at its life. An RPG rocket is not listed: the shot registry holds it.
constexpr size_t kOpenCap = 16;
uint16_t         g_open[kOpenCap] = {};
size_t           g_nOpen          = 0;

// The fallback looks at the open rockets on every tenth tick.
constexpr uint32_t kFallbackEveryTicks = 10;
uint32_t           g_fallbackTick      = 0;

// Developer red arm (config_registry_rows_dev_shots.inc): no cue is sent and none shown.
bool CueOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_cue_off);
    return s;
}

coop::net::Session* HostSession() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host ? s : nullptr;
}

// The slot's puppet's place as its pose stream put it, with no engine call: the near list is a bound of 400 m, so the
// interpolation's trail does not matter to it.
bool PuppetLocation(uint8_t slot, FVector& loc) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->TryGetStreamedLocation(loc);
}

bool HostPlayerLocation(FVector& loc) {
    void* me = coop::players::Registry::Get().Local();
    return me && ue_wrap::engine::TryGetActorLocation(me, loc);
}

coop::net::ShotCuePayload MakeCue(uint8_t shooter, const Row& row, uint16_t seq, uint8_t flags, const float origin[3],
                                  const float dir[3], const float end[3]) {
    coop::net::ShotCuePayload p{};
    p.row     = row.id;
    p.slot    = shooter;
    p.shotSeq = seq;
    p.flags   = flags;
    std::memcpy(p.origin, origin, sizeof(p.origin));
    std::memcpy(p.dir, dir, sizeof(p.dir));
    std::memcpy(p.end, end, sizeof(p.end));
    return p;
}

void OpenRocket(uint16_t seq) {
    if (g_nOpen == kOpenCap) {
        for (size_t i = 1; i < g_nOpen; ++i) g_open[i - 1] = g_open[i];
        --g_nOpen;
    }
    g_open[g_nOpen++] = seq;
}

void CloseRocket(uint16_t seq) {
    for (size_t i = 0; i < g_nOpen; ++i) {
        if (g_open[i] != seq) continue;
        for (size_t j = i + 1; j < g_nOpen; ++j) g_open[j - 1] = g_open[j];
        --g_nOpen;
        return;
    }
}

// Developer red arm (config_registry_rows_dev_shots.inc): the host sends no confirm.
bool ConfirmOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hosted_confirm_off);
    return s;
}

}  // namespace

void Install(coop::net::Session* s) { g_session.store(s, std::memory_order_release); }

SlotMask SendJudged(uint8_t shooter, const Row& row, uint16_t seq, bool alt, const float origin[3], const float dir[3],
                    const float end[3]) {
    SlotMask mask;
    coop::net::Session* s = HostSession();
    if (!s || CueOff()) return mask;
    // MTA CGame.cpp:2577 relays the shooter's own packet as it came. The host writes a new cue instead, naming the shooter
    // itself and the row's class by the row: a report carries the shooter's hit entries, which a watcher never sees.
    const coop::net::ShotCuePayload p =
        MakeCue(shooter, row, seq, alt ? coop::net::kShotCueAlt : uint8_t{0}, origin, dir, end);
    LaneCounters& lane  = detail::MutCounters();
    uint32_t      peers = 0;
    // MTA CGame.cpp:2577 (RelayNearbyPacket) picks the near list by each receiver's camera. We have no remote camera: the
    // receiver's puppet within kCueRangeCm of the origin, from its streamed pose, and the host's own player the same way.
    for (int to = 1; to < coop::net::kMaxPeers; ++to) {
        if (to == shooter || !s->IsSlotWorldReady(to)) continue;
        FVector at{};
        if (!PuppetLocation(static_cast<uint8_t>(to), at) || !(PL::Dist(at, origin) <= kCueRangeCm)) continue;
        if (!s->SendReliableToSlot(to, coop::net::ReliableKind::ShotCue, &p, static_cast<int>(sizeof(p)))) continue;
        mask.Set(to);
        ++lane.cueMsgs;
        ++peers;
    }
    // The host is a watcher of a client's shot, and none of its own.
    FVector me{};
    if (shooter != kHostSlot && HostPlayerLocation(me) && PL::Dist(me, origin) <= kCueRangeCm) {
        mask.Set(kHostSlot);
        show::Play(p);
    }
    // A dissolve row's shooter is also told, whatever the near list: its own copy of the cue is the host's CONFIRM that the
    // shot was judged and made, and its held placeholder is destroyed on it (shot_hosted.h, Confirm). MTA's shooter is told
    // nothing; Source's predicted entity is acknowledged by the real one's arrival (c_baseentity.cpp:2091-2106), where here the
    // acknowledgement is a ShotCue by seq beside the host's actor, and a placeholder no confirm reaches ends at its bound.
    if (row.hosted == HostedMode::Dissolve && shooter != kHostSlot && !ConfirmOff() &&
        s->SendReliableToSlot(shooter, coop::net::ReliableKind::ShotCue, &p, static_cast<int>(sizeof(p)))) {
        ++lane.cueMsgs;
        ++lane.hostedConfirmsSent;
    }
    if (mask.None()) return mask;
    ++lane.cuesSent;
    if (g_sentSaid < kSaidCap) {
        ++g_sentSaid;
        UE_LOGI("shots: cue sent shooter=%u seq=%u row=%u peers=%u host=%d", static_cast<unsigned>(shooter),
                static_cast<unsigned>(seq), static_cast<unsigned>(row.id), static_cast<unsigned>(peers),
                mask.Has(kHostSlot) ? 1 : 0);
    }
    return mask;
}

void SendOwn(const Row& row, uint16_t seq, bool alt, const float origin[3], const float dir[3], const float end[3]) {
    const SlotMask mask = SendJudged(kHostSlot, row, seq, alt, origin, dir, end);
    if (mask.None() && row.id != kRpgRow) return;
    // Only a shot with a copy to end or a blast to wait for keeps a ring entry: a trace row's would only push the others out.
    if (RowHasShowCopy(row) || row.kind == Kind::Launcher) judge::NoteOwnCue(row, seq, origin, dir, end, mask);
    if (row.kind == Kind::Launcher && row.id != kRpgRow) OpenRocket(seq);
}

bool SendRpgReplay(uint8_t shooter, int viewer, uint32_t sample, const coop::net::RpgRocketPose& rocket,
                   const float dir[3]) {
    coop::net::Session* s = HostSession();
    if (!s || CueOff()) return false;
    coop::net::ShotCuePayload p = MakeCue(shooter, *FindRow(kRpgRow), rocket.shotSeq, coop::net::kShotCueRpgReplay,
                                         rocket.pos, dir, rocket.rot);
    p.rpgSample = sample;
    if (viewer == kHostSlot) return show::Play(p);
    return s->SendReliableToSlot(viewer, coop::net::ReliableKind::ShotCue, &p, static_cast<int>(sizeof(p)));
}

void SendEffect(uint8_t shooter, const Row& row, uint16_t seq, uint32_t targetEid, const float origin[3]) {
    coop::net::Session* s = HostSession();
    if (!s || CueOff()) return;
    coop::net::ShotEffectPayload p{};
    p.row         = row.id;
    p.shooterSlot = shooter;
    p.shotSeq     = seq;
    p.targetEid   = targetEid;
    LaneCounters& lane = detail::MutCounters();
    uint32_t      told = 0;
    // The near list is the cue's (MTA CGame.cpp:2577, RelayNearbyPacket); the shooter is told whatever its place, since its own
    // add of the component was the one refused.
    for (int to = 1; to < coop::net::kMaxPeers; ++to) {
        if (!s->IsSlotWorldReady(to)) continue;
        if (to != shooter) {
            FVector at{};
            if (!PuppetLocation(static_cast<uint8_t>(to), at) || !(PL::Dist(at, origin) <= kCueRangeCm)) continue;
        }
        if (!s->SendReliableToSlot(to, coop::net::ReliableKind::ShotEffect, &p, static_cast<int>(sizeof(p)))) continue;
        ++lane.effectLookSent;
        ++told;
    }
    if (g_sentSaid < kSaidCap) {
        ++g_sentSaid;
        UE_LOGI("shots: effect look sent shooter=%u seq=%u row=%u target=%u peers=%u", static_cast<unsigned>(shooter),
                static_cast<unsigned>(seq), static_cast<unsigned>(row.id), static_cast<unsigned>(targetEid),
                static_cast<unsigned>(told));
    }
}

void SendSpent(uint8_t slot, uint16_t seq) {
    if (slot == kHostSlot) {
        CloseRocket(seq);
        judge::SpendBlast(kHostSlot, seq);
    }
    coop::net::Session* s = HostSession();
    if (!s) return;
    judge::CueRecord rec;
    if (!judge::TakeCue(slot, seq, rec) || !RowHasShowCopy(*rec.row)) return;
    const coop::net::ShotCuePayload p =
        MakeCue(slot, *rec.row, seq, coop::net::kShotCueSpent, rec.origin, rec.dir, rec.end);
    LaneCounters& lane = detail::MutCounters();
    uint32_t      to   = 0;
    rec.mask.ForEach([&](int peer) {
        if (peer == kHostSlot) {
            show::Play(p);
            ++to;
        } else if (s->SendReliableToSlot(peer, coop::net::ReliableKind::ShotCue, &p, static_cast<int>(sizeof(p)))) {
            ++lane.cueMsgs;
            ++lane.spentMsgs;
            ++to;
        }
    });
    if (g_spentSaid < kSaidCap) {
        ++g_spentSaid;
        UE_LOGI("shots: cue spent shooter=%u seq=%u row=%u to=%u", static_cast<unsigned>(slot),
                static_cast<unsigned>(seq), static_cast<unsigned>(rec.row->id), static_cast<unsigned>(to));
    }
}

bool WatchingOwnBlasts() { return g_nOpen != 0 || registry::WatchingRpgs(); }

void OnOwnBlast(void* sourceObject) {
    if (!sourceObject) return;
    const uint16_t seq = coop::shots::SeqOf(sourceObject);
    // The unknown is the point of the line: whether an explosion's source IS the rocket the body recorded. An explosion
    // that is no shot actor's (a barrel) says nothing.
    if (!g_ownSourceSaid && (seq != 0 || IsShotActorClass(R::ClassOf(sourceObject)))) {
        g_ownSourceSaid = true;
        UE_LOGI("shots: own blast source seq=%u resolved=%d", static_cast<unsigned>(seq), seq != 0 ? 1 : 0);
    }
    if (seq != 0) {
        registry::MarkAsked(seq);
        SendSpent(kHostSlot, seq);
    }
}

void Tick() {
    if (g_nOpen == 0) return;
    if (++g_fallbackTick < kFallbackEveryTicks) return;
    g_fallbackTick = 0;
    // The rocket's actor is gone and no blast was seen for it (its source did not resolve, or it died with none): its
    // copies end now rather than at their life. The list is edited as it is read.
    uint16_t gone[kOpenCap];
    size_t   nGone = 0;
    for (size_t i = 0; i < g_nOpen; ++i)
        if (!registry::IsLiveSeq(g_open[i])) gone[nGone++] = g_open[i];
    for (size_t i = 0; i < nGone; ++i) SendSpent(kHostSlot, gone[i]);
}

void OnWorldChange() {
    g_nOpen        = 0;
    g_fallbackTick = 0;
}

void OnDisconnect() {
    const LaneCounters& lane = GetCounters();
    if (lane.cuesSent || lane.spentMsgs)
        UE_LOGI("shots: cue end shots=%llu msgs=%llu spent=%llu", static_cast<unsigned long long>(lane.cuesSent),
                static_cast<unsigned long long>(lane.cueMsgs), static_cast<unsigned long long>(lane.spentMsgs));
    OnWorldChange();
    g_sentSaid      = 0;
    g_spentSaid     = 0;
    g_ownSourceSaid = false;
}

}  // namespace coop::shots::cue
