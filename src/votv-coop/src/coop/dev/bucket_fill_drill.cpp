// coop/dev/bucket_fill_drill.cpp -- see coop/dev/bucket_fill_drill.h.
//
// Each step ends on an event: the client's ask answered, a row applied, a word of the other peer. A bound only says INVALID.

#include "coop/dev/bucket_fill_drill.h"

#include "bucket_drill_detail.h"  // co-located private header: the bucket drill's calendar arm (frozen water in December)
#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/stand_check.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/bucket_own_water.h"
#include "coop/props/bucket_pour.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::bucket_fill_drill {
namespace {

namespace B   = ue_wrap::bucket;
namespace CAL = coop::dev::bucket_drill::detail;
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace OI  = ue_wrap::object_index;
namespace OW  = coop::bucket_own_water;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;

// The words: a marker is word<<24 | value. Levels are in hundredths of a cm.
constexpr uint32_t kEnded = 1;   // host: the drill is over
constexpr uint32_t kName = 2;    // host: the bucket's element id
constexpr uint32_t kRisen = 3;   // client: its level after the dip
constexpr uint32_t kTilted = 4;  // client: its level after the tilt
constexpr uint32_t kTaken = 5;   // host: it took 3 cm; the seq of its row
constexpr uint32_t kStrays = 6;  // client: the blobs born with no fall of its own since kTaken
constexpr uint32_t kAfter = 7;   // client: its level after the host's row
constexpr uint32_t kFailed = 8;  // client: what failed, as a Why
constexpr uint32_t kStuck = 9;   // client: the step it could not go on from
constexpr uint32_t kPoured = 10; // client: its bucket is poured out and the splashes have stopped
enum Why : uint32_t { kNoRise = 1, kNotAsked = 2, kDrained = 3 };

constexpr uint64_t kBoundMs = 90000;      // a wait that ends on no event says INVALID after this
constexpr int kStableTicks = 30;          // ticks in a row with no open ask before a level is read
constexpr int kRollTicks = 20;            // ticks a tilt is held before the next step of it
constexpr int kAfterTicks = 120;          // ticks after the host's row, so a blob its difference would pour is born
constexpr float kRollStepDeg = 2.f;
constexpr float kRollMaxDeg = 100.f;
constexpr float kRunDegPerTick = 1.f;    // the pour leg tips the bucket on without stopping
constexpr float kPourToCm = 11.f;         // and down to this, just over the rim height the game calls empty
constexpr int kHeldBlobs = 6;             // the pour leg's asks for a fall wait for this many blobs
constexpr float kKeptCm = 5.f;            // water a copy still holds
constexpr float kHalf = 0.6f;             // the tilt ends once the level is under this share of the risen one
constexpr float kTakeCm = 3.f;            // what the host takes
constexpr float kNearCm = 1.f;            // two copies this near are the same
constexpr float kDipCm = 25.f;            // the bucket's origin this far under the surface
constexpr float kLiftCm = 60.f;           // and this far above it once lifted
constexpr float kReachCm = 220.f;         // a stand this near the dip point keeps the grip and the host's reach

coop::net::Session* g_session = nullptr;
bool g_enabled = false, g_ended = false, g_thawed = false;
int g_step = 0, g_ticks = 0;
uint32_t g_markBase = 0, g_eid = 0, g_seq = 0;
uint64_t g_stepAt = 0;
uint64_t g_asks = 0, g_answers = 0;
uint64_t g_asksAt = 0, g_answersAt = 0;   // CLIENT: the counts at the grip
unsigned g_strayBase = 0;
unsigned g_spawnedAt = 0, g_refusedAt = 0;   // HOST: the pour blobs counted before the client's pour
uint64_t g_aheadAt = 0;                       // HOST: and those of them taken ahead of any credit
float g_risen = 0.f, g_roll = 0.f, g_hostLevel = 0.f;
ue_wrap::CachedObjRef g_bucket;   // HOST: the bucket it stood
ue_wrap::FVector g_dip{};         // CLIENT: the dip point on the water's surface

uint64_t Now() { return ::GetTickCount64(); }
bool Past(uint64_t ms) { return Now() - g_stepAt > ms; }

void Go(int step) {
    g_step = step;
    g_stepAt = Now();
    g_ticks = 0;
}

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kBucketFill, token);
    else DM::Send(*g_session, DM::Tag::kBucketFill, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say("bucket_fill", o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kBucketFill) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kBucketFill, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

uint32_t Centi(float v) { return static_cast<uint32_t>(std::lround((v < 0.f ? 0.f : v) * 100.f)); }
float Back(uint32_t v) { return static_cast<float>(v) / 100.f; }

// The drill's leg: off, on (the carried water both ways) or pour (the splashes that run ahead of their fall).
const std::string& LegName() {
    static const std::string leg = coop::config::ResolveEnum(::coop::config_registry::rows::bucket_fill_drill);
    return leg;
}
bool On() { return LegName() != "off"; }
bool Pouring() { return LegName() == "pour"; }

float Water(void* bucket) {
    B::Plain p;
    return bucket && B::ReadPlain(bucket, p) && std::isfinite(p.height) ? p.height : -1.f;
}

// Every unfrozen water volume: its box's middle, half extent and yaw, and its surface.
struct Pool {
    ue_wrap::FVector at{}, ext{};
    float yaw = 0.f, surface = 0.f, dist = 0.f;
};
struct Pools {
    ue_wrap::FVector from;
    std::vector<Pool> all;
    int frozen = 0;
};

void OnWater(void* ctx, void* vol, int32_t) {
    Pools& n = *static_cast<Pools*>(ctx);
    if (!vol || !R::IsLive(vol) || R::NameStartsWith(R::NameOf(vol), L"Default__")) return;
    void* const cls = R::ClassOf(vol);
    int32_t frozenOff = -1;
    uint8_t frozenMask = 0;
    const int32_t boxOff = R::FindPropertyOffset(cls, L"Box"), depthOff = R::FindPropertyOffset(cls, L"depth_w");
    if (boxOff < 0 || depthOff < 0 || !R::FindBoolProperty(cls, L"frozen", frozenOff, frozenMask)) return;
    const char* const p = static_cast<const char*>(vol);
    if ((p[frozenOff] & frozenMask) != 0) {
        ++n.frozen;
        return;
    }
    void* box = nullptr;
    std::memcpy(&box, p + boxOff, sizeof(box));
    const int32_t extOff = box ? R::FindPropertyOffset(R::ClassOf(box), L"BoxExtent") : -1;
    Pool w;
    ue_wrap::FVector scale{};
    ue_wrap::FRotator rot{};
    if (extOff < 0 || !E::TryGetComponentLocation(box, w.at) || !E::TryGetComponentWorldRotation(box, rot) ||
        !E::TryGetComponentWorldScale(box, scale))
        return;
    std::memcpy(&w.ext, static_cast<const char*>(box) + extOff, sizeof(w.ext));
    w.ext = {std::fabs(w.ext.X * scale.X), std::fabs(w.ext.Y * scale.Y), std::fabs(w.ext.Z * scale.Z)};
    w.yaw = rot.Yaw * 0.0174532925f;
    std::memcpy(&w.surface, p + depthOff, sizeof(w.surface));
    w.dist = std::hypot(w.at.X - n.from.X, w.at.Y - n.from.Y, w.surface - n.from.Z);
    n.all.push_back(w);
}

Pools FindWater(const ue_wrap::FVector& from) {
    static Pools n;
    n = Pools{from};
    OI::ForEachClass([](void*, void* cls, void*) {
        for (void* c = cls; c; c = R::SuperStructOf(c))
            if (R::NameEquals(R::NameOf(c), L"waterVolume_C")) {
                OI::ForEachInstance(cls, &OnWater, &n);
                return;
            }
    }, nullptr);
    std::sort(n.all.begin(), n.all.end(), [](const Pool& a, const Pool& b) { return a.dist < b.dist; });
    return n;
}

// The HOST's scene: a checked floor by a water volume, within reach of a point of its surface. The dip points are the box's
// middle and a ring near its sides.
bool FindScene(void* walker, const Pools& pools, ue_wrap::FVector& stand, ue_wrap::FVector& dip) {
    const char* why = "";
    for (const Pool& w : pools.all)
        for (int q = 0; q < 9; ++q) {
            const float lx = q == 0 ? 0.f : 0.85f * w.ext.X * std::cos(static_cast<float>(q) * 0.7854f);
            const float ly = q == 0 ? 0.f : 0.85f * w.ext.Y * std::sin(static_cast<float>(q) * 0.7854f);
            const ue_wrap::FVector p{w.at.X + lx * std::cos(w.yaw) - ly * std::sin(w.yaw),
                                     w.at.Y + lx * std::sin(w.yaw) + ly * std::cos(w.yaw), w.surface};
            for (const float up : {0.f, 60.f, -60.f, 120.f})
                for (float r = 80.f; r <= 200.f; r += 40.f)
                    for (int k = 0; k < 12; ++k) {
                        const float a = static_cast<float>(k) * 0.5236f;
                        if (!coop::director::CheckedStand(walker, {p.X + r * std::cos(a), p.Y + r * std::sin(a), p.Z + up},
                                                          p.Z + up, nullptr, &stand, &why))
                            continue;
                        if (std::hypot(stand.X - p.X, stand.Y - p.Y, stand.Z - (p.Z - kDipCm)) > kReachCm) continue;
                        dip = p;
                        return true;
                    }
        }
    UE_LOGW("[BUCKET-FILL] no place by any water: %s", why);
    return false;
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (const auto stuck = Heard(kStuck); !stuck.empty())
        return End(RV::Outcome::Invalid, "the client could not go on, at its step %u", stuck[0]);
    if (const auto failed = Heard(kFailed); !failed.empty())
        return End(RV::Outcome::Fail, "%s", failed[0] == kNoRise ? "the client's bucket did not keep the water it took"
                                   : failed[0] == kNotAsked ? "the client's bucket lost water and none was asked of the host"
                                                            : "the client's bucket drained to nothing in a tilt of about half");
    // The pour leg's red refuses the first blob ahead of its fall: said at once.
    if (Pouring() && g_step >= 2) {
        if (const unsigned refused = coop::bucket_pour::RefusedBlobs() - g_refusedAt)
            return End(RV::Outcome::Fail, "%u blobs of the pour were refused", refused);
    }
    if (g_step > 0 && Past(kBoundMs)) return End(RV::Outcome::Invalid, "no end of the host's step %d", g_step);
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || !GuestIn(s)) {
            g_stepAt = Now();
            return;
        }
        if (Past(kBoundMs)) return End(RV::Outcome::Invalid, "no unfrozen water and a floor by it");
        ue_wrap::FVector mine{};
        if (!E::TryGetActorLocation(me, mine)) return;
        CAL::CalendarForce();   // the host's date must not freeze the water
        const Pools pools = FindWater(mine);
        if (pools.all.empty()) {
            if (!pools.frozen) return End(RV::Outcome::Invalid, "this world holds no water volume");
            if (!g_thawed) {
                g_thawed = true;
                CAL::CalendarThaw();
            }
            return;
        }
        ue_wrap::FVector stand{}, dip{};
        if (!FindScene(me, pools, stand, dip) || !coop::teleport_client::OrderToPose(s, 1, stand, {0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "the client could not be sent to a place by water");
        // The bucket on the client's side of the stand away from the water, so it stays empty until it is gripped.
        const float dx = stand.X - dip.X, dy = stand.Y - dip.Y, len = (std::max)(std::hypot(dx, dy), 1.f);
        g_bucket.Set(coop::dev::coffee_drill::detail::SpawnProp(
            L"prop_bucket_C", {stand.X + dx / len * 60.f, stand.Y + dy / len * 60.f, stand.Z}, nullptr));
        if (!g_bucket.Get()) return End(RV::Outcome::Invalid, "the bucket did not spawn");
        g_dip = dip;
        UE_LOGI("[BUCKET-FILL] the host sent the client to (%.0f,%.0f,%.0f), by water at (%.0f,%.0f), surface %.0f", stand.X,
                stand.Y, stand.Z, dip.X, dip.Y, dip.Z);
        return Go(1);
    }
    case 1: {
        const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(g_bucket.Get());
        if (e == coop::element::kInvalidId) return;
        g_eid = static_cast<uint32_t>(e);
        g_spawnedAt = coop::bucket_pour::SpawnedBlobs();
        g_refusedAt = coop::bucket_pour::RefusedBlobs();
        g_aheadAt = OW::Ahead();
        Say(kName, g_eid);
        return Go(2);
    }
    case 2:   // the dip: both read the same risen level
    case 3: { // the tilt: both read the same lower level; the pour leg judges the blobs instead
        if (g_step == 3 && Pouring()) {
            if (Heard(kPoured).empty()) return;
            const unsigned spawned = coop::bucket_pour::SpawnedBlobs() - g_spawnedAt;
            const unsigned ahead = static_cast<unsigned>(OW::Ahead() - g_aheadAt);
            UE_LOGI("[BUCKET-FILL] the pour: %u blobs spawned on the host, %u taken ahead of their fall", spawned, ahead);
            if (!ahead) return End(RV::Outcome::Invalid, "no splash came ahead of its fall");
            return End(RV::Outcome::Pass, "a pour that runs ahead of its fall loses no blob: %u spawned, %u ahead", spawned, ahead);
        }
        const auto heard = Heard(g_step == 2 ? kRisen : kTilted);
        if (heard.empty()) return;
        void* const b = g_bucket.Get();
        if (!b) return End(RV::Outcome::Invalid, "the host's bucket left its world");
        const float theirs = Back(heard[0]), here = Water(b);
        UE_LOGI("[BUCKET-FILL] after the %s the client's copy holds %.1f, the host's %.1f", g_step == 2 ? "dip" : "tilt",
                theirs, here);
        if (std::fabs(theirs - here) > kNearCm || here <= kKeptCm)
            return End(RV::Outcome::Fail, "after the %s the copies hold %.1f (client) and %.1f (host)",
                       g_step == 2 ? "dip" : "tilt", theirs, here);
        if (g_step == 2) {
            g_risen = here;
            return Go(3);
        }
        if (here > g_risen - kNearCm) return End(RV::Outcome::Fail, "the tilt took nothing from the host's %.1f", g_risen);
        // The tilt's blobs went ahead of the client's word on the same lane: the host spawns them all and refuses none.
        const unsigned spawned = coop::bucket_pour::SpawnedBlobs() - g_spawnedAt;
        const unsigned refused = coop::bucket_pour::RefusedBlobs() - g_refusedAt;
        UE_LOGI("[BUCKET-FILL] the tilt's pour: %u blobs spawned on the host, %u refused", spawned, refused);
        if (!spawned || refused)
            return End(RV::Outcome::Fail, "the tilt's pour: %u blobs spawned on the host, %u refused", spawned, refused);
        B::Plain w;
        if (!B::ReadPlain(b, w)) return End(RV::Outcome::Invalid, "the host's bucket did not read");
        B::WritePlain(b, here - kTakeCm, w.soap, w.alcoholP, w.alcohol, w.alcReady);
        B::CallUpd(b);
        g_seq = coop::bucket_sync::MarkDirty(b);
        g_hostLevel = Water(b);
        if (!g_seq || g_hostLevel > here - kTakeCm + 0.5f)
            return End(RV::Outcome::Invalid, "the host's own take changed nothing (%.1f)", g_hostLevel);
        Say(kTaken, g_seq);
        return Go(4);
    }
    case 4: {
        const auto after = Heard(kAfter);
        if (after.empty()) return;
        const auto strays = Heard(kStrays);
        void* const b = g_bucket.Get();
        if (!b || strays.empty()) return End(RV::Outcome::Invalid, "the host's bucket or the client's count is gone");
        const float theirs = Back(after[0]), here = Water(b);
        UE_LOGI("[BUCKET-FILL] after the host's take the client holds %.1f, the host %.1f (took to %.1f), stray blobs %u",
                theirs, here, g_hostLevel, strays[0]);
        if (std::fabs(theirs - g_hostLevel) > kNearCm || std::fabs(here - g_hostLevel) > 0.5f || strays[0] != 0)
            return End(RV::Outcome::Fail, "the take fell past %.1f: client %.1f, host %.1f, stray blobs %u", g_hostLevel, theirs,
                       here, strays[0]);
        return End(RV::Outcome::Pass, "a client's carried bucket keeps both ways of its water, and a row lowers it once");
    }
    default:
        return;
    }
}

void Stuck(const char* what) {
    UE_LOGW("[BUCKET-FILL] the client cannot go on: %s", what);
    Say(kStuck, static_cast<uint32_t>(g_step));
    Go(99);
}

void Failed(Why why) {
    Say(kFailed, why);
    Go(99);
}

// Holds the gripped bucket at `z` over the dip point, rolled by `roll`, as its drill poses it.
void Pose(void* bucket, float z, float roll) {
    E::SetActorLocationAndRotation(bucket, {g_dip.X, g_dip.Y, z}, {0.f, 0.f, roll});
}

// Ticks in a row with nothing open for the bucket.
bool Stable(int ticks) {
    g_ticks = OW::Settled(g_eid) ? g_ticks + 1 : 0;
    return g_ticks >= ticks;
}

void ClientTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me) || g_step == 99 || !Heard(kEnded).empty()) return;
    if (g_step > 0 && Past(kBoundMs)) return Stuck("no way on in time");
    void* const b = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    if (g_step >= 2 && g_step <= 5) {
        if (!b) return Stuck("its copy is gone");
        if (!E::IsMainPlayerGrabbing(me, b)) return Stuck("the grip was lost");
        // Nothing open and fewer answers than asks: one of them ended by its time bound.
        if (OW::Settled(g_eid) && OW::Asks() - g_asksAt > OW::Answers() - g_answersAt)
            return Stuck("an ask ended by its time bound, unanswered");
    }
    switch (g_step) {
    case 0: {
        const auto named = Heard(kName);
        if (named.empty()) return;
        g_eid = named[0];
        return Go(1);
    }
    case 1: {   // it stands where the host sent it, beside its copy
        ue_wrap::FVector mine{}, at{};
        if (!b || !E::TryGetActorLocation(me, mine) || !E::TryGetActorLocation(b, at) ||
            std::hypot(mine.X - at.X, mine.Y - at.Y, mine.Z - at.Z) > 300.f)
            return;
        if (Water(b) > 1.f) return Stuck("its bucket holds water before the dip");
        // The client's own unfrozen water nearest to the bucket: the host's scene stands it beside one.
        const Pools pools = FindWater(mine);
        if (pools.all.empty()) return Stuck("no unfrozen water on the client");
        const Pool* best = nullptr;
        float bestD = 1e30f;
        ue_wrap::FVector bestP{};
        for (const Pool& w : pools.all) {
            const float dx = mine.X - w.at.X, dy = mine.Y - w.at.Y;
            const float lx = std::clamp(dx * std::cos(w.yaw) + dy * std::sin(w.yaw), -0.85f * w.ext.X, 0.85f * w.ext.X);
            const float ly = std::clamp(-dx * std::sin(w.yaw) + dy * std::cos(w.yaw), -0.85f * w.ext.Y, 0.85f * w.ext.Y);
            const ue_wrap::FVector p{w.at.X + lx * std::cos(w.yaw) - ly * std::sin(w.yaw),
                                     w.at.Y + lx * std::sin(w.yaw) + ly * std::cos(w.yaw), w.surface};
            const float d = std::hypot(p.X - mine.X, p.Y - mine.Y, p.Z - mine.Z);
            if (d >= bestD) continue;
            best = &w;
            bestD = d;
            bestP = p;
        }
        if (!best || !ue_wrap::player_grab::PickUpIntoHand(me, b)) return Stuck("it could not grip its bucket");
        g_dip = bestP;
        g_answers = OW::Answers();
        g_asksAt = OW::Asks();
        g_answersAt = OW::Answers();
        UE_LOGI("[BUCKET-FILL] the client dips at (%.0f,%.0f), surface %.0f, %.0f cm off", g_dip.X, g_dip.Y, g_dip.Z, bestD);
        return Go(2);
    }
    case 2: {   // in the water until the host has answered the rise
        Pose(b, g_dip.Z - kDipCm, 0.f);
        if (OW::Answers() == g_answers || !Stable(kStableTicks)) return;
        g_risen = Water(b);
        UE_LOGI("[BUCKET-FILL] the dip's answer leaves the client's copy at %.1f", g_risen);
        if (g_risen <= kKeptCm) return Failed(kNoRise);
        Say(kRisen, Centi(g_risen));
        g_asks = OW::Asks();
        g_answers = OW::Answers();
        g_roll = 0.f;
        if (Pouring()) OW::dev::HoldFallAsks(g_eid, kHeldBlobs);
        return Go(3);
    }
    case 3: {   // lifted out and tilted step by step until about half is left, over three answers at least
        // Out of the water: under it the game fills the bucket again at every tick until it passes horizontal, and
        // past that the rim cuts it all at once.
        Pose(b, g_dip.Z + kLiftCm, g_roll);
        const float level = Water(b);
        if (Pouring()) {
            if (level > kPourToCm) {
                g_ticks = 0;
                // The bucket's own tick can lag the drill's by a quarter second: the roll stops at its maximum and the
                // step waits for the pour, which its bound calls INVALID.
                g_roll = (std::min)(g_roll + kRunDegPerTick, kRollMaxDeg);
                return;
            }
            // The game bursts while the drawn level stands over 1 cm from the water; the ticks after send the last burst.
            B::Plain w;
            if (!B::ReadPlain(b, w)) return Stuck("its bucket did not read");
            if (std::fabs(w.heightInterp - w.height) > 1.f) {
                g_ticks = 0;
                return;
            }
            if (++g_ticks < kStableTicks) return;
            UE_LOGI("[BUCKET-FILL] poured out: tipped by %.0f degrees the client's copy holds %.1f", g_roll, level);
            Say(kPoured);
            return Go(99);
        }
        if (level < g_risen - kNearCm && OW::Asks() == g_asks && OW::Settled(g_eid)) return Failed(kNotAsked);
        if (level <= kKeptCm) return Failed(kDrained);
        if (!Stable(kRollTicks)) return;
        if (OW::Answers() >= g_answers + 3 && level <= kHalf * g_risen) return Go(4);
        g_ticks = 0;
        g_roll += kRollStepDeg;
        if (g_roll > kRollMaxDeg) return Stuck("the rim never cut the water to half");
        return;
    }
    case 4: {
        Pose(b, g_dip.Z + kLiftCm, g_roll);
        if (!Stable(kStableTicks)) return;
        const float level = Water(b);
        UE_LOGI("[BUCKET-FILL] tilted by %.0f degrees the client's copy holds %.1f after %llu answers", g_roll, level,
                static_cast<unsigned long long>(OW::Answers() - g_answers));
        if (level <= kKeptCm) return Failed(kDrained);
        Say(kTilted, Centi(level));
        return Go(5);
    }
    case 5: {   // lifted out, upright, until the host's take has landed
        Pose(b, g_dip.Z + kLiftCm, 0.f);
        const auto taken = Heard(kTaken);
        if (taken.empty()) return;
        if (!g_seq) {   // the word is ahead of the row it names
            g_seq = taken[0];
            g_strayBase = coop::bucket_pour::StrayBlobs();
        }
        if (coop::bucket_sync::dev::AppliedSeq(g_eid) < g_seq) return;
        return Go(6);
    }
    case 6: {
        if (!b) return Stuck("its copy is gone");
        Pose(b, g_dip.Z + kLiftCm, 0.f);
        if (++g_ticks < kAfterTicks) return;
        const unsigned strays = coop::bucket_pour::StrayBlobs() - g_strayBase;
        Say(kStrays, strays);
        Say(kAfter, Centi(Water(b)));
        UE_LOGI("[BUCKET-FILL] after the host's row the client's copy holds %.1f, stray blobs %u", Water(b), strays);
        return Go(99);
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kBucketFill);
        g_stepAt = Now();
    }
    if (g_ended) return;
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick();
}

void OnDisconnect() {
    if (!On()) return;
    CAL::CalendarRestore();
    g_enabled = g_ended = g_thawed = false;
    g_step = g_ticks = 0;
    g_eid = g_seq = 0;
    g_strayBase = g_spawnedAt = g_refusedAt = 0;
    g_aheadAt = 0;
    g_risen = g_roll = g_hostLevel = 0.f;
    g_bucket.Set(nullptr);
}

}  // namespace coop::dev::bucket_fill_drill
