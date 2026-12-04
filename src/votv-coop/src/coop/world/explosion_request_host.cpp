// coop/world/explosion_request_host.cpp -- the host's judgement of a client's blast, and the spawn of the
// blast: see coop/world/explosion_request.h. Each judge answers Done for an accepted or a refused message and Wait
// only where an honest sender's message is early (the hand lane still owes the slot's state, or the shot a projectile's
// blast names is still queued in the shots lane). Game thread.

#include "explosion_request_internal.h"  // co-located private header (src tree, not include/)

#include "coop/net/peer_lag.h"
#include "coop/net/session.h"
#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_rows.h"
#include "coop/world/explosion_recipe.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/world/explosion.h"
#include "ue_wrap/world/explosion_source.h"

#include <cstdint>

namespace coop::explosion_request::detail {
namespace {

namespace RC = coop::explosion_recipe;
namespace XS = ue_wrap::explosion_source;
namespace X  = ue_wrap::explosion;
namespace R  = ue_wrap::reflection;
using ue_wrap::FVector;
using coop::net::Served;
namespace PL = coop::net::peer_lag;

// A grenade or pipe bomb is held to its fuse; this much more is allowed on top.
constexpr uint64_t kFuseSlackMs = 2000;
constexpr uint64_t kGrenadeFuseMs  = 3000;
constexpr uint64_t kPipebombFuseMs = 6000;

// How far from the shooter a hand blast may be, before the speed travelled in one round trip.
constexpr float kHandBlastCm  = 300.0f;

// The slack on a rocket's reach (its speed is its shot row's). A sticky bomb rides whatever it struck, so its point is
// unbounded but by the world.
constexpr float kRocketReachSlackCm = 500.0f;
constexpr float kStickyReachCm = 20000.0f;

float RttMs(uint8_t slot) {
    coop::net::Session* s = SessionPtr();
    const int rtt = s ? s->rttMsForSlot(slot) : -1;
    const float ms = rtt < 0 ? PL::kUnmeasuredRttMs : static_cast<float>(rtt);
    return ms > PL::kMaxRttMs ? PL::kMaxRttMs : ms;
}

// The slot's puppet and its location, or null.
coop::RemotePlayer* PuppetOf(uint8_t slot, FVector& loc) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    if (!rp || !rp->valid() || !rp->GetActor() || !rp->TryGetLocation(loc)) return nullptr;
    return rp;
}

const char* KindName(RC::RequestKind kind) {
    switch (kind) {
        case RC::RequestKind::Projectile: return "projectile";
        case RC::RequestKind::Hand:       return "hand";
        case RC::RequestKind::Self:       return "self";
        case RC::RequestKind::Atv:        return "atv";
    }
    return "unknown";
}

// A judge's Wait for a hand state it is owed, counted: a head that waits again on the next tick counts again. The
// wait on a shot still queued is not counted.
Served Wait() {
    ++MutCounters().waited;
    return Served::Wait;
}

// A blast of one of the three judged families was spawned: the kind's accept count and the accept line.
void NoteAccepted(uint8_t slot, RC::RequestKind kind, XS::Kind src, const float loc[3]) {
    ++MutCounters().requestsAccepted[KindSlot(kind)];
    UE_LOGI("[EXPLOSION] request accepted kind=%s class=%ls slot=%u at (%.0f,%.0f,%.0f)", KindName(kind),
            XS::ClassName(src), static_cast<unsigned>(slot), loc[0], loc[1], loc[2]);
}

}  // namespace

// The blast itself: the host's own parameters for the source, spawned natively inside the lane's scope so the birth
// seam leaves it alone; the host's capture of its begin-play carries it to every peer. Refuses and counts only its
// own two failures; the caller counts and says the accept.
// A fireball's blast takes its class's own defaults (fireball_C's force, radius and damage, and its scale on all three
// axes), which its Blueprint writes onto the explosion it spawns; false when they do not read, and the recipe's stand.
bool FireballDefaults(X::Params& params, float scale[3]) {
    void* const cdo = R::FindClassDefaultObject(XS::ClassName(XS::Kind::Fireball));
    if (!cdo) return false;
    const auto read = [cdo](const wchar_t* name, float& out) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(cdo), name);
        if (off < 0) return false;
        out = *reinterpret_cast<const float*>(static_cast<const char*>(cdo) + off);
        return true;
    };
    float sc = 1.0f;
    if (!read(L"Force", params.force) || !read(L"Radius", params.radius) || !read(L"Damage", params.damage)) return false;
    if (read(L"Scale", sc) && sc > 0.0f) scale[0] = scale[1] = scale[2] = sc;
    return true;
}

bool HostSpawn(uint8_t slot, XS::Kind src, const float loc[3], float level) {
    if (!X::ResolveNow(X::Cls::Explosion)) {
        Refuse(slot, Refusal::Unresolved);
        return false;
    }
    X::Params params{};
    float scale[3];
    RC::RecipeFor(src, level, params, scale);
    if (src == XS::Kind::Fireball && !FireballDefaults(params, scale)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGW("[EXPLOSION] fireball_C's defaults did not read: its blast takes explosion_C's own");
        }
    }
    const float rot[3] = {0.0f, 0.0f, 0.0f};
    void* actor = nullptr;
    {
        coop::explosion_sync::LaneSpawnScope scope;
        actor = X::SpawnDeferred(X::Cls::Explosion, loc, rot, scale, params, nullptr);
    }
    if (!actor) {
        Refuse(slot, Refusal::SpawnFailed);
        return false;
    }
    return true;
}

// A rocket's or sticky bomb's blast, bounded by the judged shot it names (coop/shots/shot_judge.h: the shot's report was
// judged there, its place, row and age are the ring's). A report still queued makes the blast wait, uncounted; one that was
// never made, was refused, is past its life or evicted, or has blasted already refuses it.
Served JudgeShotBlast(uint8_t slot, Slot&, const RequestItem& it) {
    namespace SJ = coop::shots::judge;
    const coop::net::ExplosionRequestPayload& p = it.p;
    const XS::Kind src = RC::KindOfSrcClass(p.srcClass);
    const auto     seq = static_cast<uint16_t>(p.shotId);   // the receive edge passed only 1..0xFFFF
    SJ::JudgedShot shot;
    const SJ::Found found = SJ::FindJudged(slot, seq, it.recvMs, shot);
    if (found == SJ::Found::Pending) return Served::Wait;
    if (found != SJ::Found::Judged) {
        Refuse(slot, Refusal::UnknownShot);
        return Served::Done;
    }
    // The shot's one blast is spent on any decided ask, accepted or not; a wait (above) spends nothing.
    SJ::SpendBlast(slot, seq);
    // The shot's show copies end with its one blast's decision, the refused ask included: the shooter's rocket is gone
    // either way, and a refused one has no blast to wait for.
    coop::shots::cue::SendSpent(slot, seq);
    // The shot's row says which blast it may ask for: a rocket's row asks for srcClass 1, a sticky bomb's for 2.
    if (shot.row->blastSrc != p.srcClass) {
        Refuse(slot, Refusal::Malformed);
        return Served::Done;
    }

    // MTA sends a rocket's blast relative to the closest remote player and the server re-bases it on that player's
    // server position, which compensates lag. This lane compensates nothing: the point is absolute, and the host
    // bounds it by the shot's origin. reference/mtasa-blue/Client/mods/deathmatch/logic/CClientExplosionManager.cpp:159-185
    // (the origin choice), reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2843-2867 (the re-base).
    float reach = 0.0f;
    switch (shot.row->blastModel) {
        case coop::shots::BlastModel::Fixed:
            reach = kStickyReachCm;
            break;
        case coop::shots::BlastModel::Flight: {
            const float flightMs = it.recvMs > shot.judgedAtMs ? static_cast<float>(it.recvMs - shot.judgedAtMs) : 0.0f;
            reach = shot.row->speedCmS * (flightMs + RttMs(slot) + PL::kRetransmitSlackMs) / 1000.0f +
                    kRocketReachSlackCm;
            break;
        }
        case coop::shots::BlastModel::None:
            Refuse(slot, Refusal::Malformed);   // a row with no blast cannot have passed the srcClass compare above
            return Served::Done;
    }
    const FVector origin{shot.origin[0], shot.origin[1], shot.origin[2]};
    if (!(PL::Dist(origin, p.loc) <= reach)) {
        Refuse(slot, Refusal::Reach);
        return Served::Done;
    }
    if (HostSpawn(slot, src, p.loc, 0.0f)) NoteAccepted(slot, RC::RequestKind::Projectile, src, p.loc);
    return Served::Done;
}

Served JudgeBody(uint8_t slot, Slot&, const RequestItem& it) {
    const coop::net::ExplosionRequestPayload& p = it.p;
    const XS::Kind src = RC::KindOfSrcClass(p.srcClass);
    FVector at{};
    coop::RemotePlayer* rp = nullptr;

    // MTA marks no player's explosion once and checks no weapon (CGame.cpp:2831-2932); here a hand blast needs its
    // explosive in the hand within its fuse, and a self blast needs a living puppet and the bucket's pace.
    if (p.kind == static_cast<uint8_t>(RC::RequestKind::Hand)) {
        const uint64_t fuse = src == XS::Kind::Pipebomb ? kPipebombFuseMs : kGrenadeFuseMs;
        if (!coop::hand_history::HeldWithin(slot, XS::ClassName(src), fuse + kFuseSlackMs, it.recvMs)) {
            if (coop::hand_item::HandStateOwed(slot)) return Wait();
            Refuse(slot, Refusal::NoExplosive);
            return Served::Done;
        }
        rp = PuppetOf(slot, at);
        if (!rp) {
            Refuse(slot, Refusal::NoPuppet);
            return Served::Done;
        }
        if (!(PL::Dist(at, p.loc) <= PL::Slack(PL::kMaxPlayerSpeedCmS, RttMs(slot), kHandBlastCm))) {
            Refuse(slot, Refusal::HandBound);
            return Served::Done;
        }
        if (HostSpawn(slot, src, p.loc, 0.0f)) NoteAccepted(slot, RC::RequestKind::Hand, src, p.loc);
        return Served::Done;
    }
    if (p.kind == static_cast<uint8_t>(RC::RequestKind::Self)) {
        rp = PuppetOf(slot, at);
        if (!rp) {
            Refuse(slot, Refusal::NoPuppet);
            return Served::Done;
        }
        // The same alive test as the hit judge (Registry::LifeOf).
        if (coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive) {
            Refuse(slot, Refusal::PuppetDead);
            return Served::Done;
        }
        const float loc[3] = {at.X, at.Y, at.Z};
        if (HostSpawn(slot, src, loc, RC::ClampLevel(p.pillLevel)))
            NoteAccepted(slot, RC::RequestKind::Self, src, loc);
        return Served::Done;
    }
    Refuse(slot, Refusal::Malformed);  // the receive edge queues only these two kinds here
    return Served::Done;
}

}  // namespace coop::explosion_request::detail
