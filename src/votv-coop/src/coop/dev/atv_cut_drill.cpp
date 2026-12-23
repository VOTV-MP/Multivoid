// coop/dev/atv_cut_drill.cpp -- see coop/dev/atv_cut_drill.h.

#include "coop/dev/atv_cut_drill.h"

#include "atv_gate_drill_detail.h"   // co-located private header of the gate drill: ChooseAtv and CopyResolves
#include "atv_seat.h"                // co-located private header: the game's own seat verb

#include "coop/dev/atv_drive.h"
#include "coop/interactables/atv_corrector.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest.h"   // IsClientRole
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_rig.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_nav.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

namespace coop::dev::atv_cut_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace AD = coop::dev::atv_drive;
namespace DE = coop::atv_drill_events;
namespace RV = coop::rig_verdict;
namespace A  = ue_wrap::atv;
using AD::OnGt;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const char* kTag = "atv-cut";
constexpr char kEndMark[] = "cut_end";
constexpr int kJoinS = 480;          // the client's boot, join and world load
constexpr int kWalkS = 420;          // the host's walk and seat
constexpr int kSignalS = 120;        // an event the lane records
constexpr uint32_t kRestBlocks = 100;   // the parked copy is read over this many blocks, before and after it is put back
constexpr float kAsideCm = 40.f;     // step 1: the copy is moved this far, past the rest limit and under the warp distance
constexpr float kDipCm = 5.f;        // and its body may drop this far below its height after it is put back
constexpr float kStillCms = 2.f;     // the host's ATV is parked under this
constexpr float kSlopeMinDeg = 10.f, kSlopeMaxDeg = 20.f;   // the slope leg's ground, along the ATV and level across it
constexpr float kAcrossMaxDeg = 4.f;
constexpr float kArmCm = 120.f;      // the ground is read this far ahead, behind, left and right of a place
constexpr float kTurnDeg = 60.f;     // the throw: turned in place past the corrector's angle, so it needs no room above (a garage roof)
constexpr float kLiftCm = 60.f;      // clear of the ground it is turned over
constexpr float kThrowCms = 600.f;   // and this fast along X
constexpr float kMovingCms = 100.f;  // the cut judged is one that found the copy moving
constexpr float kAxleDeg = 150.f;    // with its rear axle this far from the angle its brake holds: nearly half a turn, some 50 cm of roll
constexpr int kAxleOffDeg = 90;      // the brake may have swung it back this near before the corrector acts, no nearer
constexpr int kAxleSetDeg = 3;       // and it stands within this of that angle afterwards; the brake itself allows one
constexpr float kPutNearCm = 5.f;    // a copy put down stays within the corrector's own band of its author
constexpr float kSlackCms = 5.f;     // the fastest body's speed after the cut, over the author's, at most
constexpr float kPulledCm = 150.f;   // step 3: a wheel is pulled this far from its axle
constexpr float kCrawlCms = 10.f;    // step 4: the host's ATV crawls at this speed over this far, a halt drawn out
constexpr float kCrawlCm = 60.f;
constexpr float kCrawlNearCm = 5.f;  // and at every block the copy stands within the corrector's own band of the place in it
constexpr float kRoomCm = 300.f;     // the open room above a slope the host is put on

std::atomic<bool> g_ended{false};
bool g_host = false;
std::wstring g_key;

const char* Me() { return g_host ? "host" : "client"; }

// The run's end, said once by the peer that decided it and marked for the other.
void End(RV::Outcome what, const std::string& text) {
    if (g_ended.exchange(true)) return;
    PS::Mark(kEndMark, text);
    RV::Say(kTag, what, "%s", text.c_str());
}

void Invalid(const std::string& why) { End(RV::Outcome::Invalid, std::string("on the ") + Me() + ": " + why); }

bool Aborted() {
    std::string text;
    if (!g_ended.load() && PS::Peek(kEndMark, text)) g_ended.store(true);
    return g_ended.load();
}

// Polls `done` each step. False when the run ended or the bound passed (INVALID said).
bool Await(const std::string& what, int boundS, const std::function<bool()>& done) {
    UE_LOGI("atv-cut: the %s waits for %s (%d s)", Me(), what.c_str(), boundS);
    for (int i = 0; i < boundS * 10; ++i) {
        if (Aborted()) return false;
        if (done()) return true;
        PS::detail::SleepStep();
    }
    Invalid(what + " not within " + std::to_string(boundS) + " s");
    return false;
}

bool AwaitMark(const char* name, std::string& out, int boundS) {
    return Await(std::string("the signal '") + name + "'", boundS, [&] { return PS::Peek(name, out); });
}

bool WorldReady() {
    return Await("the announced world", kJoinS, [] {
        bool ready = false;
        OnGt([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
        return ready;
    });
}

float Speed() {
    float speed = -1.f;
    OnGt([&] {
        FVector lin{}, ang{};
        void* const atv = AD::Atv(g_key);
        if (atv && ue_wrap::engine::GetActorRootPhysicsVelocity(atv, lin, ang))
            speed = std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z);
    });
    return speed;
}

float Degrees(float rise, float run) { return std::atan2(rise, run) * 180.f / 3.14159265f; }

// The host's ATV, with the host in it, put on the nearest ground that climbs ahead of it by kSlopeMinDeg to kSlopeMaxDeg: NavMesh
// places on rings about it, sixteen headings at each. False with INVALID said.
bool PutOnSlope() {
    bool put = false;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        FVector base{};
        FRotator rot{};
        if (!atv || !A::GetRootTransform(atv, base, rot)) return;
        const auto ground = [atv](const FVector& p, float reach, FVector& out) {
            return ue_wrap::engine::ProjectToNav(atv, p, {30.f, 30.f, reach}, &out);
        };
        for (float ring = 600.f; ring <= 9000.f && !put; ring += 300.f) {
            for (int b = 0; b < 16 && !put; ++b) {
                const float bearing = static_cast<float>(b) * 3.14159265f / 8.f;
                FVector at{};
                if (!ground({base.X + ring * std::cos(bearing), base.Y + ring * std::sin(bearing), base.Z}, 200.f + 0.3f * ring, at)) continue;
                for (int h = 0; h < 16 && !put; ++h) {
                    const float yaw = static_cast<float>(h) * 3.14159265f / 8.f;
                    const float fx = std::cos(yaw) * kArmCm, fy = std::sin(yaw) * kArmCm;
                    FVector ahead{}, behind{}, right{}, left{};
                    if (!ground({at.X + fx, at.Y + fy, at.Z}, kArmCm, ahead) || !ground({at.X - fx, at.Y - fy, at.Z}, kArmCm, behind) ||
                        !ground({at.X - fy, at.Y + fx, at.Z}, kArmCm, right) || !ground({at.X + fy, at.Y - fx, at.Z}, kArmCm, left))
                        break;   // no open ground about this place, whatever the heading
                    const float climb = Degrees(ahead.Z - behind.Z, 2.f * kArmCm), across = Degrees(right.Z - left.Z, 2.f * kArmCm);
                    if (climb < kSlopeMinDeg || climb > kSlopeMaxDeg || std::fabs(across) > kAcrossMaxDeg) continue;
                    ue_wrap::trace::Hit above;
                    if (!ue_wrap::trace::LineHitStatDyn(atv, {at.X, at.Y, at.Z + 20.f}, {at.X, at.Y, at.Z + kRoomCm}, &above) || above.blocked)
                        break;
                    put = ue_wrap::atv_rig::TeleportRig(atv, {at.X, at.Y, at.Z + 60.f}, {climb, yaw * 180.f / 3.14159265f, -across}) &&
                          ue_wrap::atv_rig::SetRigVelocity(atv, FVector{}, FVector{});
                    UE_LOGI("atv-cut: the host's ATV is put on a slope of %.0f degrees at (%.0f,%.0f,%.0f), %.0f cm away",
                            static_cast<double>(climb), static_cast<double>(at.X), static_cast<double>(at.Y),
                            static_cast<double>(at.Z), static_cast<double>(ring));
                }
            }
        }
    });
    if (!put) Invalid("no open slope lies about the host's ATV");
    return put;
}

// The brake on and the ATV at rest. The brake key is a toggle and a parked ATV may stand on it already.
bool Park() {
    std::string why;
    bool braked = false;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        braked = atv && A::GetBrake(atv);
    });
    if (!braked && !AD::Brake(g_key, why)) {
        Invalid(why);
        return false;
    }
    int still = 0;
    return Await("the parked ATV at rest", kSignalS, [&still] {
        const float v = Speed();
        still = v >= 0.f && v <= kStillCms ? still + 1 : 0;
        return still >= 5;   // one still read may be the top of a bounce
    });
}

// The host's ATV moved up its slope at kCrawlCms, placed at every step and given that speed, then left where it is.
bool Crawl() {
    float gone = 0.f;
    auto last = std::chrono::steady_clock::now();
    if (!Await("the crawl", kSignalS, [&] {
            const auto now = std::chrono::steady_clock::now();
            const float step = kCrawlCms * std::chrono::duration<float>(now - last).count();
            last = now;
            bool moved = false;
            OnGt([&] {
                void* const atv = AD::Atv(g_key);
                FVector at{};
                FRotator rot{};
                if (!atv || !A::GetRootTransform(atv, at, rot)) return;
                const FVector ahead = ue_wrap::root_frame::FromRootFrame({1.f, 0.f, 0.f}, FVector{}, rot);
                moved = ue_wrap::atv_rig::TeleportRig(atv, {at.X + ahead.X * step, at.Y + ahead.Y * step, at.Z + ahead.Z * step}, rot) &&
                        ue_wrap::atv_rig::SetRigVelocity(atv, {ahead.X * kCrawlCms, ahead.Y * kCrawlCms, ahead.Z * kCrawlCms}, FVector{});
            });
            if (moved) gone += step;
            return gone >= kCrawlCm;
        }) ||
        !Park())   // let go on a slope it creeps back first, and the copy is measured beside where it stops
        return false;
    PS::Mark("h_crawled");
    return true;
}

void RunHost() {
    std::string t, why, key;   // the host waits for the client alone: a host announces no world
    if (!AwaitMark("c_ready", t, kJoinS)) return;
    g_key = coop::dev::atv_gate_drill::detail::ChooseAtv();
    if (g_key.empty()) return Invalid("this world has no ATV the drill can use");
    for (const wchar_t c : g_key) key.push_back(c < 128 ? static_cast<char>(c) : '?');
    PS::Mark("atv-key", key);
    if (!AD::WalkToAtv(g_key, why)) return Invalid(why);
    coop::dev::atv_seat::SitTry sit;
    if (!Await("the driver's seat", kWalkS, [&] {
            bool done = false;
            OnGt([&] {
                void* const atv = AD::Atv(g_key);
                void* const me = AD::Me();
                done = atv && me && coop::dev::atv_seat::TrySit(me, atv, sit);
            });
            return done;
        }))
        return;
    if (!AD::ReadVitals(g_key).seated) return Invalid("the driver's seat was not granted");
    if (!Park()) return;
    PS::Mark("h_parked");
    if (!AwaitMark("flat_done", t, kWalkS) || !PutOnSlope() || !Park()) return;
    PS::Mark("h_on_slope");
    if (!AwaitMark("wheels_done", t, kWalkS) || !Crawl()) return;
    Await("the client's verdict", kWalkS, [] { return Aborted(); });
}

// How the parked copy lies: its lowest, highest and last height, how far it stood from its author at most, its fastest read and
// what the corrector did, over kRestBlocks blocks.
struct Lie {
    float low = 1e9f, high = -1e9f, last = 0.f, apart = 0.f;
    unsigned long long jumps = 0;   // the times it was put back, by any rule
};
bool ReadRest(const char* when, Lie& lie) {
    uint32_t cursor = DE::Count(DE::kPoseApplied);
    uint32_t blocks = 0;
    const int32_t tag = DE::KeyTag(g_key);
    float vMax = 0.f;
    coop::atv_corrector::Counters before{}, after{};
    OnGt([&] { before = coop::atv_corrector::ReadCounters(); });
    if (!Await("the parked copy's blocks", kSignalS, [&] {
            DE::Rec r;
            while (DE::Next(DE::kPoseApplied, cursor, r))
                if (r.i0 == tag) {
                    ++blocks;
                    lie.apart = (std::max)(lie.apart, r.f2);
                }
            FVector at{};
            FRotator rot{};
            bool read = false;
            OnGt([&] { read = A::GetRootTransform(AD::Atv(g_key), at, rot); });
            if (read) {
                lie.low = (std::min)(lie.low, at.Z);
                lie.high = (std::max)(lie.high, at.Z);
                lie.last = at.Z;
                vMax = (std::max)(vMax, Speed());
            }
            return blocks >= kRestBlocks;
        }))
        return false;
    if (lie.high < lie.low) {
        Invalid("the parked copy's place never read");
        return false;
    }
    OnGt([&] { after = coop::atv_corrector::ReadCounters(); });
    UE_LOGI("atv-cut: the parked copy %s, over %u blocks: height %.1f to %.1f cm, fastest %.0f cm/s, warps %llu, stall cuts %llu, "
            "rest re-places %llu", when, blocks, static_cast<double>(lie.low), static_cast<double>(lie.high), static_cast<double>(vMax),
            static_cast<unsigned long long>(after.warps - before.warps),
            static_cast<unsigned long long>(after.stallWarps - before.stallWarps), after.restPlaces - before.restPlaces);
    lie.jumps = (after.warps - before.warps) + (after.stallWarps - before.stallWarps) + (after.restPlaces - before.restPlaces);
    return true;
}

// The copy moved from where it lies, all of it, at `speed` along X. False with INVALID said.
bool MoveCopy(float aside, float up, float turn, float speed, float axle = 0.f) {
    bool moved = false;
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        FVector at{};
        FRotator rot{};
        if (!atv || !A::GetRootTransform(atv, at, rot)) return;
        at.X += aside;
        at.Z += up;
        rot.Yaw += turn;
        moved = ue_wrap::atv_rig::TeleportRig(atv, at, rot) && (axle == 0.f || ue_wrap::atv_rig::TurnAxle(atv, axle)) &&
                ue_wrap::atv_rig::SetRigVelocity(atv, FVector{speed, 0.f, 0.f}, FVector{});
    });
    if (!moved) Invalid("the copy could not be moved");
    else UE_LOGI("atv-cut: the copy is moved %.0f cm aside, %.0f cm up and turned %.0f degrees, at %.0f cm/s", static_cast<double>(aside),
                 static_cast<double>(up), static_cast<double>(turn), static_cast<double>(speed));
    return moved;
}

// The corrector's next cut of the copy after `cursor` that found it at `minSpeed` or faster.
bool AwaitCut(uint32_t cursor, float minSpeed, DE::Rec& cut) {
    int32_t copy = -1;
    OnGt([&] { copy = ue_wrap::reflection::InternalIndexOf(AD::Atv(g_key)); });
    return Await("the corrector's cut of the copy", kSignalS, [&] {
        while (DE::Next(DE::kCut, cursor, cut))
            if (cut.i0 == copy && cut.f2 >= minSpeed) return true;
        return false;
    });
}

// The two steps on the ground the host's ATV is parked on. True when both held; else the run's end is said.
bool Leg(const char* ground) {
    Lie before, after;
    if (!ReadRest("before", before)) return false;
    char line[220];
    DE::Rec cut;
    uint32_t cursor = DE::Count(DE::kCut);
    if (!MoveCopy(kAsideCm, 0.f, 0.f, 0.f) || !AwaitCut(cursor, 0.f, cut) || !ReadRest("after it was put back", after)) return false;
    const float dip = before.last - after.low;   // from the settled height, not the settling's lowest
    std::snprintf(line, sizeof(line), "step 1, %s: put back, the copy's body dropped %.1f cm below its height (at most %.0f)", ground,
                  static_cast<double>(dip), static_cast<double>(kDipCm));
    if (dip > kDipCm) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);

    cursor = DE::Count(DE::kCut);
    if (!MoveCopy(0.f, kLiftCm, kTurnDeg, kThrowCms, kAxleDeg) || !AwaitCut(cursor, kMovingCms, cut)) return false;
    std::snprintf(line, sizeof(line), "step 2, %s: the copy moved at %.0f cm/s, and at %.0f cm/s right after the cut to an author at %.0f cm/s",
                  ground, static_cast<double>(cut.f2), static_cast<double>(cut.f0), static_cast<double>(cut.f1));
    if (cut.f0 < 0.f) {
        Invalid(std::string("the copy's speed after the cut did not read: ") + line);
        return false;
    }
    if (cut.f0 > cut.f1 + kSlackCms) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);
    std::snprintf(line, sizeof(line), "step 2, %s: the copy's axle stood %d degrees off its brake at the cut (turned %.0f) and %d after it (at most %d)",
                  ground, cut.i1, static_cast<double>(kAxleDeg), cut.i2, kAxleSetDeg);
    if (std::abs(cut.i1) < kAxleOffDeg) {
        Invalid(std::string("the axle had turned back before the cut: ") + line);
        return false;
    }
    if (std::abs(cut.i2) > kAxleSetDeg) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);
    Lie put;
    if (!ReadRest("after it was thrown", put)) return false;
    std::snprintf(line, sizeof(line), "step 2, %s: the copy put down was put back %llu times more (none) and stood at most %.1f cm from its author (at most %.0f)",
                  ground, put.jumps, static_cast<double>(put.apart), static_cast<double>(kPutNearCm));
    if (put.jumps > 0 || put.apart > kPutNearCm) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);
    return true;
}

// Step 3, inside one game-thread call, so the physics has no say: each wheel in turn is pulled off its suspension, and the rig put
// where it stands has it back at its axle. False with the run's end said.
bool PulledWheels() {
    float off[3] = {-1.f, -1.f, -1.f}, back[3] = {-1.f, -1.f, -1.f};
    OnGt([&] {
        void* const atv = AD::Atv(g_key);
        FVector at{};
        FRotator rot{};
        for (int i = 0; i < 3; ++i) {
            if (!atv || !A::GetRootTransform(atv, at, rot) || !ue_wrap::atv_rig::PullWheelOff(atv, i, kPulledCm)) return;
            off[i] = ue_wrap::atv_rig::WheelOffAxle(atv, i);
            if (ue_wrap::atv_rig::TeleportRig(atv, at, rot)) back[i] = ue_wrap::atv_rig::WheelOffAxle(atv, i);
        }
        ue_wrap::atv_rig::SetRigVelocity(atv, FVector{}, FVector{});
    });
    char line[220];
    std::snprintf(line, sizeof(line), "step 3: wheels pulled %.0f, %.0f and %.0f cm off their axles lie %.0f, %.0f and %.0f cm from them once the rig is put",
                  static_cast<double>(off[0]), static_cast<double>(off[1]), static_cast<double>(off[2]), static_cast<double>(back[0]),
                  static_cast<double>(back[1]), static_cast<double>(back[2]));
    for (int i = 0; i < 3; ++i) {
        if (off[i] < kPulledCm / 2.f || back[i] < 0.f) {
            Invalid(std::string("a wheel was not pulled or did not read: ") + line);
            return false;
        }
        if (back[i] > kDipCm) {
            End(RV::Outcome::Fail, line);
            return false;
        }
    }
    UE_LOGI("atv-cut: %s", line);
    return true;
}

// Step 4: the host's ATV crawls, then creeps back down its slope against the brake; the copy follows with no jump of any
// kind and stays beside it all the way. While the author moves, the copy's rear axle is kept turned off its brake's angle, so it
// comes to rest with it wrong: the corrector then puts it right where the copy stands.
bool FollowsCrawl() {
    Lie before, after;
    if (!ReadRest("before the crawl", before)) return false;
    coop::atv_corrector::Counters from{};
    OnGt([&] { from = coop::atv_corrector::ReadCounters(); });
    uint32_t cursor = DE::Count(DE::kPoseApplied);
    const int32_t tag = DE::KeyTag(g_key);
    int blocks = 0;
    uint32_t axleCursor = DE::Count(DE::kAxle);
    bool moves = false, turned = false;
    DE::Rec set;   // the axle put right at a rest, after it was turned
    unsigned long long jumps = 0, steps = 0;
    char line[230];
    // Read at each poll: the ring holds some thirteen seconds of blocks, and a jump is a verdict at once.
    const auto failed = [&] {
        DE::Rec r;
        while (DE::Next(DE::kPoseApplied, cursor, r)) {
            if (r.i0 != tag) continue;
            ++blocks;
            after.apart = (std::max)(after.apart, r.f2);
        }
        coop::atv_corrector::Counters to{};
        OnGt([&] {
            to = coop::atv_corrector::ReadCounters();
            void* const atv = AD::Atv(g_key);
            if (!atv) return;
            const int32_t copy = ue_wrap::reflection::InternalIndexOf(atv);
            while (DE::Next(DE::kAxle, axleCursor, r)) {
                if (r.i0 != copy) continue;
                moves = r.i1 == 0;
                if (!moves && turned && std::abs(set.i2) < kAxleOffDeg) set = r;
            }
            if (!moves || std::abs(set.i2) >= kAxleOffDeg) return;
            const float off = ue_wrap::atv_rig::AxleOffBrake(atv);
            if (std::fabs(off) < static_cast<float>(kAxleOffDeg) + 30.f) turned = ue_wrap::atv_rig::TurnAxle(atv, kAxleDeg - off) || turned;
        });
        jumps = (to.stallWarps - from.stallWarps) + (to.warps - from.warps) + (to.restPlaces - from.restPlaces);
        steps = to.slowSteps - from.slowSteps;
        std::snprintf(line, sizeof(line), "step 4: beside an author crawling %.0f cm at %.0f cm/s the copy jumped %llu times (none), took %llu steps and "
                      "stood at most %.1f cm from it (at most %.0f), over %d blocks", static_cast<double>(kCrawlCm), static_cast<double>(kCrawlCms),
                      jumps, steps, static_cast<double>(after.apart), static_cast<double>(kCrawlNearCm), blocks);
        return jumps > 0 || after.apart > kCrawlNearCm;
    };
    PS::Mark("wheels_done");
    std::string t;
    bool bad = false;
    if (!Await("the crawl's end", kSignalS, [&] {
            bad = failed();
            return bad || PS::Peek("h_crawled", t);
        }))
        return false;
    if (!bad && !ReadRest("after the crawl", after)) return false;
    if (bad || failed()) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    if (blocks < 20) {
        Invalid(std::string("too few blocks of the crawl: ") + line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);
    std::snprintf(line, sizeof(line), "step 4: as its author came to rest the copy's axle stood %d degrees off its brake and was put to %d (at most %d)",
                  set.i2, set.i3, kAxleSetDeg);
    if (std::abs(set.i2) < kAxleOffDeg) {
        Invalid(std::string("no rest found the axle turned: ") + line);
        return false;
    }
    if (std::abs(set.i3) > kAxleSetDeg) {
        End(RV::Outcome::Fail, line);
        return false;
    }
    UE_LOGI("atv-cut: %s", line);
    return true;
}

void RunClient() {
    std::string t;
    if (!WorldReady()) return;
    PS::Mark("c_ready");
    if (!AwaitMark("atv-key", t, kSignalS)) return;
    g_key.assign(t.begin(), t.end());
    if (!Await("the copy of the host's ATV", kSignalS, [] { return coop::dev::atv_gate_drill::detail::CopyResolves(g_key); })) return;
    if (!AwaitMark("h_parked", t, kWalkS + kWalkS)) return;
    if (!Leg("flat")) return;
    PS::Mark("flat_done");
    if (!AwaitMark("h_on_slope", t, kWalkS) || !Leg("slope") || !PulledWheels() || !FollowsCrawl()) return;
    End(RV::Outcome::Pass, "on flat ground and on a slope a copy put back keeps its height and takes its author's speed, a pulled wheel goes to its axle, and it follows a crawl without a jump");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    g_host = !harness::autotest::IsClientRole();
    if (!g_host) {
        uint8_t slot = coop::players::kPeerIdUnknown;
        for (int i = 0; i < 2400 && slot == coop::players::kPeerIdUnknown; ++i) {
            slot = coop::players::Registry::Get().LocalPeerId();
            if (slot == coop::players::kPeerIdUnknown) ::Sleep(100);
        }
        if (slot != 1) {
            UE_LOGI("atv-cut: this client is slot %d: it takes no part", static_cast<int>(slot));
            return 0;
        }
    }
    if (!PS::Begin(kTag)) return 0;
    UE_LOGI("atv-cut: the %s starts", Me());
    if (g_host) RunHost();
    else RunClient();
    return 0;
}

}  // namespace coop::dev::atv_cut_drill
