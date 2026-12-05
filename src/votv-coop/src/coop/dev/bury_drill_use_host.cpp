// coop/dev/bury_drill_use_host.cpp -- the HOST half of the bury use arms (see coop/dev/bury_drill_use.h): the hole beside the client's
// mound, the dirtball the client takes, and the watch of the fill_thrown arm. The client half is coop/dev/bury_drill_use.cpp.

#include "coop/dev/bury_drill_use.h"

#include "bury_drill_use_detail.h"

#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::bury_drill_use {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace H  = ue_wrap::dirthole_hole;
namespace D  = ue_wrap::dirthole_item;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

using detail::Dist;
using detail::kBallMark;
using detail::kHostRestMark;
using detail::kRestCmPerS;
using detail::kStandMark;
using detail::kThrownMark;

constexpr uint32_t kHostRestPolls = 8;     // consecutive host polls (250 ms each) a copy of the ball is at rest: a physics settle, no verdict clock
constexpr float kBallNearHoleCm = 600.f;   // the host's copy of the thrown ball is the dirtball nearest the hole within this
constexpr float kRingsCm[] = {150.f, 250.f};   // the host's hole stands this far from the mound: outside its 40 cm reveal
constexpr int kBearings = 8;
constexpr float kStandReachCm = 230.f;     // the hole stands within this of the client: under the host's 300 cm reach, its puppet trailing its body
constexpr float kFarMinCm = 1800.f;        // the hostile arm's far hole stands beside a mound at least this far from the client's
constexpr size_t kFarCandidates = 6;       // the mounds one try of the far hole looks beside, nearest first (each is up to 16 line traces)
constexpr float kBallRingsCm[] = {350.f, 450.f};   // the host's dirtball lies this far from the client's place, on a ring of kBearings
constexpr float kBallFromHoleCm = 300.f;           // and more than this from every hole, so it overlaps none
constexpr float kBallLiftCm = 40.f;                // the drop above the ground the ball is spawned at

// A hole of the game's own spawn beside `mound`: the first of two rings (150 and 250 cm, eight bearings each) where the dig's ground trace
// takes the ground within 200 cm of the mound's height, and, when `player` is given, within the client's reach of it.
void* StageAround(const ue_wrap::FVector& mound, const ue_wrap::FVector* player) {
    for (const float r : kRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({mound.X + r * std::cos(a), mound.Y + r * std::sin(a), mound.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - mound.Z) >= 200.f) continue;
            if (player && Dist(g.point, *player) > kStandReachCm) continue;
            H::Hole h;
            h.at = g.point;
            h.matType = g.matType;
            void* const hole = H::Spawn(h);
            if (!hole) continue;
            UE_LOGI("bury-drill: the host dug a hole of its own at %.0f %.0f %.0f (%.0f cm from the mound at %.0f %.0f %.0f)",
                    static_cast<double>(g.point.X), static_cast<double>(g.point.Y), static_cast<double>(g.point.Z), static_cast<double>(r),
                    static_cast<double>(mound.X), static_cast<double>(mound.Y), static_cast<double>(mound.Z));
            return hole;
        }
    return nullptr;
}

// One instance of the dirtball class the host holds, as a ball a hole's box takes, nearest to `at` within kBallNearHoleCm; the puppet's
// own hand-held display is not a thrown ball.
struct BallPick {
    ue_wrap::FVector at;
    void* skip;
    void* best;
    float bestDist;
};

uint32_t g_hostRest = 0;
bool g_thrownSeen = false, g_hostRestMarked = false;
bool g_ballOffered = false, g_ballMarked = false;   // the host spawned the client's dirtball; its element id is marked
ue_wrap::CachedObjRef g_offeredBall;

// A spot for the client's dirtball on a ring round the client's place: ground the dig takes (a spawn there falls to rest), and more than
// kBallFromHoleCm from every hole the world holds, the staged one and any older one, so the ball overlaps none. False when no point has both.
bool BallSpot(const Stand& st, ue_wrap::FVector& out) {
    std::vector<void*> holes;
    H::LiveHoles(holes);
    for (const float r : kBallRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({st.player.X + r * std::cos(a), st.player.Y + r * std::sin(a), st.player.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - st.player.Z) >= 200.f) continue;
            bool clear = true;
            for (void* hole : holes) {
                H::Hole h;
                if (H::Read(hole, h) && Dist(h.at, g.point) <= kBallFromHoleCm) clear = false;
            }
            if (!clear) continue;
            out = {g.point.X, g.point.Y, g.point.Z + kBallLiftCm};
            return true;
        }
    return false;
}

}  // namespace

HostBall HostOfferBall() {
    if (g_ballMarked) return HostBall::Offered;
    if (g_ballOffered && !g_offeredBall.Alive()) return HostBall::Lost;
    if (!g_ballOffered) {
        Stand st;
        void* const cls = OI::ClassByName(L"prop_dirtball_C");
        if (!cls || !ReadStand(st)) return HostBall::Wait;
        ue_wrap::FVector at{};
        if (!BallSpot(st, at)) return HostBall::NoSpot;
        void* const ball = E::SpawnActor(cls, at);
        if (!ball) return HostBall::Lost;
        g_offeredBall.Set(ball);
        g_ballOffered = true;
        UE_LOGI("bury-drill: fill_thrown: the host spawned a dirtball at %.0f %.0f %.0f, more than %.0f cm from every hole, for the client to pick up",
                static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(kBallFromHoleCm));
        return HostBall::Wait;
    }
    void* const ac = g_offeredBall.Get();
    const coop::element::ElementId eid = ac ? coop::element::Registry::Get().EidForActor(ac) : coop::element::kInvalidId;
    if (eid == coop::element::kInvalidId || eid == 0) return HostBall::Wait;   // the prop lane has not minted its element id yet
    PS::Mark(kBallMark, std::to_string(eid));
    g_ballMarked = true;
    UE_LOGI("bury-drill: fill_thrown: the host's dirtball is prop %u: named to the client", static_cast<uint32_t>(eid));
    return HostBall::Offered;
}

bool HostWatchThrown(void* hole) {
    if (g_hostRestMarked) return true;
    if (!hole) return true;   // the hole has ended: the client's own end decides
    if (!g_thrownSeen) {
        std::string unused;
        if (!PS::Peek(kThrownMark, unused)) return false;
        g_thrownSeen = true;
    }
    ue_wrap::FVector holeAt{};
    void* const cls = OI::ClassByName(L"prop_dirtball_C");
    if (!cls || !E::TryGetActorLocation(hole, holeAt)) return false;
    BallPick pick{holeAt, nullptr, nullptr, kBallNearHoleCm};
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    E::MainPlayerGrabState gs{};
    if (rp && rp->valid() && E::ReadMainPlayerGrabState(rp->GetActor(), gs)) pick.skip = gs.holdingActor;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        BallPick& p = *static_cast<BallPick*>(ctx);
        ue_wrap::FVector at{};
        if (obj == p.skip || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        const float d = Dist(at, p.at);
        if (d < p.bestDist) {
            p.bestDist = d;
            p.best = obj;
        }
    }, &pick);
    if (!pick.best) {
        g_hostRest = 0;
        return false;
    }
    const ue_wrap::FVector v = E::GetActorVelocity(pick.best);
    g_hostRest = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) < kRestCmPerS ? g_hostRest + 1 : 0;
    if (g_hostRest < kHostRestPolls) return false;
    g_hostRestMarked = true;
    PS::Mark(kHostRestMark);
    UE_LOGI("bury-drill: fill_thrown: the host's copy of the thrown ball rests %.0f cm from its hole and the hole stands", static_cast<double>(pick.bestDist));
    return true;
}

bool ReadStand(Stand& out) {
    std::string text;
    if (!PS::Peek(kStandMark, text)) return false;
    float v[6];
    const char* p = text.c_str();
    for (float& f : v) {
        char* end = nullptr;
        f = std::strtof(p, &end);
        if (end == p) return false;
        p = end;
    }
    while (*p == ' ') ++p;
    if (*p != 0) return false;
    out.mound = ue_wrap::FVector{v[0], v[1], v[2]};
    out.player = ue_wrap::FVector{v[3], v[4], v[5]};
    return true;
}

void* StageNear(const Stand& st) { return StageAround(st.mound, &st.player); }

bool StageFar(const Stand& st) {
    std::vector<void*> held;
    if (!D::ReadHeld(held)) return false;
    struct Cand {
        ue_wrap::FVector at;
        float dist;
    };
    std::vector<Cand> cands;
    for (void* actor : held) {
        D::Mound m;
        if (D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        const float d = Dist(m.at, st.mound);
        if (d >= kFarMinCm) cands.push_back({m.at, d});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    if (cands.size() > kFarCandidates) cands.resize(kFarCandidates);
    for (const Cand& c : cands)
        if (StageAround(c.at, nullptr)) return true;
    return false;
}

namespace detail {

void ResetHost() {
    g_hostRest = 0;
    g_ballOffered = g_ballMarked = false;
    g_offeredBall.Reset();
    g_thrownSeen = g_hostRestMarked = false;
}

}  // namespace detail

}  // namespace coop::dev::bury_drill_use
