// coop/dev/voice_engine_drill_walls.cpp -- the voice engine drill's two wall arms; see coop/dev/voice_engine_drill.h.
//
// walls (two peers): the host stands in turn at two places round the speaker's puppet, as far from it as each other within 200 cm, one
// with a clear line between the heads and one with the line blocked from both ends, and reads its own master mix at the tone's frequency
// at each (the baseline with no voice open, then the median in frames 25..75 of two spurts). It is put at them with the game's own
// teleport, each place checked first: the walk is not what this measures. Each level is divided by the distance gain at its place. PASS when the blocked one is at most 30% of the clear one and, with voice.walls then off for the session, at least 60%
// of it at the same blocked place. Red: VOTVCOOP_VOICE_WALLS=0 on the host.
// walls_probe (a host alone): the geometry over made-up boxes, the ears over a passing speaker, a real door closed and open, and what
// one speaker's walls cost. Red: voice_walls_ask_one.
// Neither arm has anybody hold a thing: what voice_chat leaves out of the trace is not tried here.

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/teleport_client.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"
#include "coop/voice/voice_gain.h"
#include "coop/voice/voice_walls.h"
#include "coop/voice/wall_paths.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio_stream.h"
#include "ue_wrap/engine/engine_nav.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace D  = ue_wrap::door;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace VC = coop::voice_chat;
namespace VE = coop::voice::engine_play;
namespace VW = coop::voice::walls;
using V = ue_wrap::FVector;

constexpr double kTwoPi = 6.283185307179586;

float Away(const V& a, const V& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}
float Flat(const V& a, const V& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

double Median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0.0 : v[v.size() / 2];
}

// The height of the view over the NavMesh under the player, from which a head at another place is made.
bool EyeAbove(void* player, float& eye) {
    V at{}, floor{};
    if (!E::TryGetActorLocation(player, at) || !E::ProjectToNav(player, at, V{100.f, 100.f, 300.f}, &floor)) return false;
    eye = E::GetCameraLocation().Z - floor.Z;
    return eye > 80.f && eye < 300.f;
}

// ---- walls ----

constexpr float    kRangeCm = 1500.f;       // the voice range the arm sets on the host, as near does
constexpr double   kStepBoundMs = 300000.0;
constexpr float    kStandMinCm = 300.f, kStandMaxCm = 900.f, kStandStepCm = 150.f;
constexpr int      kBearings = 16;
constexpr int      kCandidates = kBearings * 5;
constexpr int      kPerTick = 4;
constexpr float    kPairCm = 200.f;
constexpr double   kLandBoundMs = 10000.0;
constexpr float    kStoodCm = 100.f;
constexpr size_t   kBaselineReads = 8;
constexpr double   kTailMs = 300.0;         // after a spurt's end its last frames play out
constexpr uint64_t kFromFrame = 25, kToFrame = 75;
constexpr int      kSpurts = 2;
constexpr size_t   kMinReads = 16;
constexpr double   kOverBaseline = 4.0;
constexpr double   kBlockedShare = 0.3;
constexpr double   kLiveShare = 0.6;

enum class Step { Wait, Search, Land, Baseline, Level, OffWait };

struct Stand {
    V at;          // where a body stands there, its centre
    float dist;
};

struct State {
    Step step = Step::Wait;
    double stepMs = 0, closedMs = 0;
    bool analysing = false, rangeSet = false, wallsOff = false;
    bool wasOpen = false, collecting = false;
    float eye = 0.f;
    int next = 0;                // the next candidate stand
    std::vector<Stand> clear, blocked;
    V blockedAt{}, stood{};
    int place = 0;               // 0 the clear stand, 1 the blocked one, 2 the blocked one with walls off
    uint32_t spurtId = 0;
    int spurts = 0;
    std::vector<double> reads;
    double baseline = 0;
    double norm[3] = {};         // each place's level per unit of its distance gain
};
State g;

const char* PlaceName() { return g.place == 0 ? "the clear stand" : g.place == 1 ? "the blocked stand" : "the blocked stand, walls off"; }

void Go(Step s, double now) {
    g.step = s;
    g.stepMs = now;
    g.reads.clear();
}

void PutAt(const V& at, double now) {
    if (!coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, 0.f, 0.f}))
        return Invalid("the teleport to %s was refused", PlaceName());
    g.stood = at;
    Go(Step::Land, now);
}

void Take(const Stand& clear, const Stand& blocked, double now) {
    g.blockedAt = blocked.at;
    Info("the stands: a clear one %.0f cm from the speaker's head, a blocked one %.0f cm", clear.dist, blocked.dist);
    PutAt(clear.at, now);
}

void Search(void* player, void* emitter, const V& head, double now) {
    V puppet{};
    V puppetFloor{};
    if (!E::TryGetActorLocation(emitter, puppet) || !E::ProjectToNav(player, puppet, V{100.f, 100.f, 300.f}, &puppetFloor)) return;
    void* ignore[2] = {player, emitter};
    for (int n = 0; n < kPerTick && g.next < kCandidates; ++n) {
        const double angle = kTwoPi * (g.next % kBearings) / kBearings;
        const float away = kStandMinCm + kStandStepCm * static_cast<float>(g.next / kBearings);
        ++g.next;
        const V point{puppet.X + static_cast<float>(std::cos(angle)) * away, puppet.Y + static_cast<float>(std::sin(angle)) * away,
                      puppet.Z};
        V floor{};
        if (!E::ProjectToNav(player, point, V{100.f, 100.f, 300.f}, &floor)) continue;
        if (Flat(floor, puppet) < kStandMinCm || Flat(floor, puppet) > kStandMaxCm) continue;
        V body{};
        const char* why = "";
        if (!DR::CheckedStand(player, floor, puppetFloor.Z, &puppet, &body, &why)) continue;
        const V ear{floor.X, floor.Y, floor.Z + g.eye};
        V at{};
        const bool fromEar = VW::Blocked(player, ear, head, ignore, 2, at);
        if (fromEar != VW::Blocked(player, head, ear, ignore, 2, at)) continue;   // a surface only one end meets
        const Stand stand{body, Away(ear, head)};
        if (fromEar) {
            g.blocked.push_back(stand);
            for (const Stand& c : g.clear)
                if (std::fabs(c.dist - stand.dist) <= kPairCm) return Take(c, stand, now);
        } else {
            g.clear.push_back(stand);
            for (const Stand& b : g.blocked)
                if (std::fabs(stand.dist - b.dist) <= kPairCm) return Take(stand, b, now);
        }
    }
    if (g.next >= kCandidates)
        Invalid("no two stands round the speaker: %zu clear and %zu blocked, no pair within %.0f cm of the same distance",
                g.clear.size(), g.blocked.size(), kPairCm);
}

// The host has landed at a stand: it turns its view to the speaker, so the two places are heard from the same side, and the walls
// there are what the stand was picked for.
void Arrive(void* player, void* emitter, const V& head, double now) {
    if (void* const controller = E::GetController(player))
        E::SetControlRotation(controller, DR::LookAt(E::GetCameraLocation(), head));
    const V ear = E::GetCameraLocation();
    void* ignore[2] = {player, emitter};
    V at{};
    const bool fromEar = VW::Blocked(player, ear, head, ignore, 2, at);
    const bool fromMouth = VW::Blocked(player, head, ear, ignore, 2, at);
    const bool wanted = g.place != 0;
    if (fromEar != wanted || fromMouth != wanted)
        return Invalid("where the host stands, the line at %s is %s from the ear and %s from the mouth", PlaceName(),
                       fromEar ? "blocked" : "clear", fromMouth ? "blocked" : "clear");
    Info("%s: voice_walls reads %.2f, %.0f cm between the heads", PlaceName(), VW::Ask(player, ear, head, ignore, 2), Away(ear, head));
    Go(Step::Baseline, now);
}

void JudgeLevel(void* player, const V& head, double now) {
    V here{};
    if (!E::TryGetActorLocation(player, here) || Flat(here, g.stood) > kStoodCm)
        return Invalid("the host was moved from %s while it listened", PlaceName());
    const V ear = E::GetCameraLocation();
    const float gain = coop::voice::DistanceGain(Away(ear, head), head.Z - ear.Z, kRangeCm, false, VC::Walls());
    if (gain <= 0.f) return Invalid("the distance gain at %s is zero", PlaceName());
    const double level = Median(g.reads);
    g.norm[g.place] = level / gain;
    Info("%s: level %.3g over %zu readings, the place's own sound %.3g, distance gain %.3f: %.3g per unit of gain", PlaceName(), level,
         g.reads.size(), g.baseline, gain, g.norm[g.place]);
    if (g.place == 0) {
        if (level <= kOverBaseline * g.baseline)
            return Invalid("the clear stand reads %.3g, not over 4x its baseline %.3g: nothing to compare against", level, g.baseline);
        g.place = 1;
        return PutAt(g.blockedAt, now);
    }
    if (g.place == 1) {
        if (g.norm[1] > kBlockedShare * g.norm[0])
            return Fail("behind the wall the voice reads %.3g per unit of gain, %.0f%% of the clear %.3g, over %.0f%%", g.norm[1],
                        100.0 * g.norm[1] / g.norm[0], g.norm[0], 100.0 * kBlockedShare);
        g.wallsOff = true;
        if (coop::config::SetForSession(::coop::config_registry::rows::voice_walls, "0") == coop::config::SetResult::Refused)
            return Invalid("voice.walls could not be set off for the session");
        g.place = 2;
        return Go(Step::OffWait, now);
    }
    if (g.norm[2] < kLiveShare * g.norm[0])
        return Fail("with voice.walls off the blocked place reads %.3g per unit of gain, %.0f%% of the clear %.3g, under %.0f%%",
                    g.norm[2], 100.0 * g.norm[2] / g.norm[0], g.norm[0], 100.0 * kLiveShare);
    Pass("per unit of gain: clear %.3g, behind the wall %.3g (%.0f%%), there with walls off %.3g (%.0f%%)", g.norm[0], g.norm[1],
         100.0 * g.norm[1] / g.norm[0], g.norm[2], 100.0 * g.norm[2] / g.norm[0]);
}

// ---- walls_probe ----

constexpr double kProbeBoundMs = 120000.0;
constexpr double kDoorBoundMs = 10000.0;
constexpr float  kDoorSideCm = 150.f;
constexpr float  kDoorBesideCm = 35.f;    // off its middle, where the two panels meet; open, each stands 70 cm aside
constexpr float  kDoorClosedMin = 0.4f;   // less, and the voice goes round it: nothing for the door to change
constexpr float  kDoorOpenShare = 0.5f;   // what may be left of the closed reading once it is open
constexpr size_t kPairs = 15;
constexpr int    kRounds = 20;
constexpr double kOneSpeakerMs = 0.3;

enum class Probe { Wait, Doors, Opening };

struct ProbeState {
    Probe step = Probe::Wait;
    double startMs = 0, openMs = 0;
    float eye = 0.f, closed = 0.f;
    std::vector<ue_wrap::CachedObjRef> doors;
    size_t next = 0;
    int refused = 0, wayRound = 0, notShut = 0, noFloor = 0, behind = 0;   // why a door was passed over
    ue_wrap::CachedObjRef door;
    V a{}, b{};                  // the two points beside the door
};
ProbeState p;

// An axis-aligned box of the made-up world, and the first place a line from `from` meets any of them.
struct Box { V lo, hi; };
bool FirstHit(const std::vector<Box>& boxes, const V& from, const V& to, V& at) {
    const float a[3] = {from.X, from.Y, from.Z};
    const float d[3] = {to.X - from.X, to.Y - from.Y, to.Z - from.Z};
    float best = 2.f;
    for (const Box& box : boxes) {
        const float lo[3] = {box.lo.X, box.lo.Y, box.lo.Z}, hi[3] = {box.hi.X, box.hi.Y, box.hi.Z};
        float enter = 0.f, leave = 1.f;
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(d[i]) < 1e-6f) {
                if (a[i] < lo[i] || a[i] > hi[i]) leave = -1.f;
                continue;
            }
            const float t0 = (lo[i] - a[i]) / d[i], t1 = (hi[i] - a[i]) / d[i];
            enter = (std::max)(enter, (std::min)(t0, t1));
            leave = (std::min)(leave, (std::max)(t0, t1));
        }
        if (enter <= leave) best = (std::min)(best, enter);
    }
    if (best > 1.f) return false;
    at = V{from.X + d[0] * best, from.Y + d[1] * best, from.Z + d[2] * best};
    return true;
}

// p1: the geometry alone, each scene asked from both ends.
bool Geometry() {
    constexpr float kEndless = 100000.f;
    const V ear{-300.f, 0.f, 0.f}, mouth{300.f, 0.f, 0.f};
    const std::vector<Box> open;
    const std::vector<Box> wall{{{-10.f, -kEndless, -kEndless}, {10.f, kEndless, kEndless}}};
    const std::vector<Box> two{{{-210.f, -kEndless, -kEndless}, {-190.f, kEndless, kEndless}},
                               {{190.f, -kEndless, -kEndless}, {210.f, kEndless, kEndless}}};
    const std::vector<Box> doorway{{{-10.f, -kEndless, -kEndless}, {10.f, 50.f, kEndless}},
                                   {{-10.f, 150.f, -kEndless}, {10.f, kEndless, kEndless}}};
    const std::vector<Box> post{{{-10.f, -10.f, -kEndless}, {10.f, 10.f, kEndless}}};
    struct Scene { const char* name; const std::vector<Box>* boxes; float lo, hi; };
    const Scene scenes[] = {{"open air", &open, 0.f, 0.f},
                            {"one endless wall", &wall, 0.99f, 1.01f},
                            {"two walls 4 m apart", &two, 1.7f, 2.f},
                            {"a wall with a doorway 1 m beside the line", &doorway, 0.1f, 0.8f},
                            {"a post 20 cm wide", &post, 0.f, 0.3f}};
    for (const Scene& s : scenes) {
        const auto trace = [&s](const V& from, const V& to, V& at) { return FirstHit(*s.boxes, from, to, at); };
        const float value = coop::voice::WallObstruction(ear, mouth, trace);
        const float back = coop::voice::WallObstruction(mouth, ear, trace);
        Info("p1: %s reads %.3f, %.3f with ear and mouth swapped", s.name, value, back);
        if (value < s.lo || value > s.hi) {
            Fail("p1: %s reads %.3f, outside %.2f..%.2f", s.name, value, s.lo, s.hi);
            return false;
        }
        if (std::fabs(value - back) > 0.001f) {
            Fail("p1: %s reads %.3f one way and %.3f the other", s.name, value, back);
            return false;
        }
    }
    const float open1 = coop::voice::WallGain(0.f), wall1 = coop::voice::WallGain(1.f), wall2 = coop::voice::WallGain(2.f);
    Info("p1: the loudness left: open %.3f, one wall %.3f, several %.3f", open1, wall1, wall2);
    if (open1 != 1.f || wall1 > 0.5f || wall2 > 0.5f * wall1) {
        Fail("p1: the walls leave %.3f, %.3f and %.3f of the loudness: open, one wall, several", open1, wall1, wall2);
        return false;
    }
    return true;
}

// p2: a speaker crosses at 60 cm, ahead of the listener and behind, 5 cm a step.
bool PassingSpeaker() {
    for (const float x : {60.f, -60.f}) {
        const char* const where = x > 0.f ? "ahead" : "behind";
        float lastLeft = 0.f, lastRight = 0.f, worst = 0.f;
        for (int i = 0; i <= 120; ++i) {
            float left = 0.f, right = 0.f;
            coop::voice::PanGains(x, -300.f + 5.f * static_cast<float>(i), 0.f, 0.f, left, right);
            if (i > 0) worst = (std::max)({worst, std::fabs(left - lastLeft), std::fabs(right - lastRight)});
            lastLeft = left;
            lastRight = right;
        }
        float left = 0.f, right = 0.f;
        coop::voice::PanGains(x, 0.f, 0.f, 0.f, left, right);
        Info("p2: crossing %s at 60 cm, the largest step of either ear is %.4f; straight %s the ears are %.3f and %.3f", where, worst,
             where, left, right);
        if (worst > 0.05f) {
            Fail("p2: crossing %s at 60 cm, a 5 cm step moves an ear's gain by %.4f, over 0.05", where, worst);
            return false;
        }
        if (std::fabs(left - right) > 0.001f) {
            Fail("p2: straight %s the ears are not equal: %.3f and %.3f", where, left, right);
            return false;
        }
    }
    return true;
}

void ListDoors() {
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !D::IsDoor(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ue_wrap::CachedObjRef ref;
        ref.Set(o);
        p.doors.push_back(ref);
    }
    Info("p3: the world has %zu doors", p.doors.size());
}

// Whether the door is the first thing met from both ends of the line: with another wall beside it, opening it would open nothing.
bool DoorAlone(void* player, void* door, const V& a, const V& b) {
    void* ignore[1] = {player};
    for (int i = 0; i < 2; ++i) {
        ue_wrap::trace::Hit hit{};
        const bool met = ue_wrap::trace::LineHitChannel(player, i ? b : a, i ? a : b, 0, ignore, 1, &hit) && hit.blocked;
        if (met && hit.actor == door) continue;
        if (++p.behind <= 8)
            Info("p3: door %ls has %ls before it", R::ToString(R::NameOf(door)).c_str(),
                 met && hit.actor ? R::ToString(R::NameOf(hit.actor)).c_str() : L"nothing");
        return false;
    }
    return true;
}

// The two points 150 cm to each side of the door at head height, with a floor under both. Its panels slide along its own X
// (door_C moves door_L_root and door_R_root by it), so one walks through it along its Y; the line goes through one panel, not
// between the two.
bool Sides(void* player, void* door, V& a, V& b) {
    V middle{};
    if (!E::TryGetActorLocation(door, middle)) return false;
    const V forward = E::GetActorForwardVector(door);
    V heads[2];
    for (int i = 0; i < 2; ++i) {
        const float side = i == 0 ? kDoorSideCm : -kDoorSideCm;
        const V point{middle.X + forward.X * kDoorBesideCm - forward.Y * side,
                      middle.Y + forward.Y * kDoorBesideCm + forward.X * side, middle.Z};
        V floor{};
        if (!E::ProjectToNav(player, point, V{60.f, 60.f, 250.f}, &floor) || Flat(floor, point) > 60.f) {
            ++p.noFloor;
            return false;
        }
        heads[i] = V{point.X, point.Y, floor.Z + p.eye};
    }
    if (std::fabs(heads[0].Z - heads[1].Z) > 60.f) {
        ++p.noFloor;
        return false;
    }
    if (!DoorAlone(player, door, heads[0], heads[1])) return false;
    a = heads[0];
    b = heads[1];
    return true;
}

// How many of the 21 lines through the shut door, a centimetre apart about its middle, meet nothing: the gap between its panels.
int SeamCm(void* player, void* door, const V& a, const V& b) {
    const V forward = E::GetActorForwardVector(door);
    void* ignore[1] = {player};
    int clear = 0;
    for (int cm = -10; cm <= 10; ++cm) {
        const float by = static_cast<float>(cm) - kDoorBesideCm;
        V at{};
        if (!VW::Blocked(player, V{a.X + forward.X * by, a.Y + forward.Y * by, a.Z},
                         V{b.X + forward.X * by, b.Y + forward.Y * by, b.Z}, ignore, 1, at))
            ++clear;
    }
    return clear;
}

// One door a tick: closed it is asked about, then told to open by its own verb with its guards on. A door the game keeps shut is
// passed over, never forced.
void TryDoor(void* player, double now) {
    if (p.next >= p.doors.size())
        return Invalid("p3: none of %zu doors serves: %d not shut, %d without a floor on both sides, %d behind something, "
                       "%d with a way round, %d stayed shut at their own verb",
                       p.doors.size(), p.notShut, p.noFloor, p.behind, p.wayRound, p.refused);
    void* const door = p.doors[p.next++].Get();
    bool open = false, moving = false;
    if (!door || !D::TryReadOpen(door, open) || open || !D::TryReadMoving(door, moving) || moving) {
        ++p.notShut;
        return;
    }
    if (!Sides(player, door, p.a, p.b)) return;
    void* ignore[1] = {player};
    const float closed = VW::Ask(player, p.a, p.b, ignore, 1);
    if (closed <= 0.f) return Fail("p3: door %ls stands on the line, and it reads 0", R::ToString(R::NameOf(door)).c_str());
    if (closed < kDoorClosedMin) {
        ++p.wayRound;
        return;
    }
    const int seam = SeamCm(player, door, p.a, p.b);
    bool intent = false;
    if (!D::CallDoorOpen(door, false) || !D::TryReadOpenIntent(door, intent) || !intent) {
        ++p.refused;
        return;
    }
    Info("p3: door %ls reads %.2f closed and was told to open; %d of 21 lines about its middle, 1 cm apart, met nothing",
         R::ToString(R::NameOf(door)).c_str(), closed, seam);
    p.closed = closed;
    p.door.Set(door);
    p.openMs = now;
    p.step = Probe::Opening;
}

// p4: what a speaker behind something costs, 15 of them at once, 20 times over.
void Cost(void* player, float opened) {
    const V ear = E::GetCameraLocation();
    void* ignore[1] = {player};
    std::vector<V> mouths;
    for (const float up : {0.f, 300.f, -300.f})
        for (const float away : {150.f, 300.f, 600.f, 1200.f, 2000.f})
            for (int i = 0; i < 24 && mouths.size() < kPairs; ++i) {
                const double angle = kTwoPi * i / 24;
                const V mouth{ear.X + static_cast<float>(std::cos(angle)) * away, ear.Y + static_cast<float>(std::sin(angle)) * away,
                              ear.Z + up};
                V at{};
                if (VW::Blocked(player, ear, mouth, ignore, 1, at)) mouths.push_back(mouth);
            }
    if (mouths.size() < kPairs) return Invalid("p4: only %zu lines round the player are blocked, %zu are needed", mouths.size(), kPairs);
    std::vector<double> one, all;
    for (int round = 0; round < kRounds; ++round) {
        double sum = 0;
        for (const V& mouth : mouths) {
            const double from = NowMs();
            VW::Ask(player, ear, mouth, ignore, 1);
            const double took = NowMs() - from;
            one.push_back(took);
            sum += took;
        }
        all.push_back(sum);
    }
    // One reading in a hundred may be the machine's own stall; the worst one is logged.
    const size_t over = static_cast<size_t>(std::count_if(one.begin(), one.end(), [](double ms) { return ms > kOneSpeakerMs; }));
    const double worstOne = *std::max_element(one.begin(), one.end());
    const double worstAll = *std::max_element(all.begin(), all.end());
    Info("p4: one speaker median %.4f ms, worst %.4f ms, %zu of %zu over %.1f ms; %zu speakers median %.4f ms, worst %.4f ms", Median(one), worstOne, over, one.size(),
         kOneSpeakerMs, kPairs, Median(all), worstAll);
    if (over * 100 > one.size())
        return Fail("p4: one speaker's walls took over %.1f ms in %zu of %zu readings, %.3f ms at worst", kOneSpeakerMs, over, one.size(), worstOne);
    Pass("geometry and ears as expected; the door reads %.2f closed, %.2f open; one speaker %.4f ms median, %.4f ms worst, %zu at "
         "once %.4f ms median", p.closed, opened, Median(one), worstOne, kPairs, Median(all));
}

}  // namespace

void WallsHostTick() {
    if (!ToneAgreed()) return;
    const double now = NowMs();
    auto& reg = coop::players::Registry::Get();
    void* const player = reg.Local();
    coop::RemotePlayer* const rp = reg.Puppet(kSpeakerSlot);
    void* const emitter = rp ? rp->GetActor() : nullptr;
    const bool here = player && R::IsLive(player) && emitter && R::IsLive(emitter);
    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(kSpeakerSlot));
    if (g.wasOpen && !st.open) g.closedMs = now;
    g.wasOpen = st.open;

    if (g.step == Step::Wait) {
        if (!here || !VC::Enabled()) return;
        if (!VC::ThroughGame()) return Invalid("voice.through_game is off: this arm measures the engine voice");
        if (!g.rangeSet) {
            g.rangeSet = true;
            coop::config::SetValue(::coop::config_registry::rows::voice_distance_cm, "1500");
            return;
        }
        if (std::fabs(VC::RangeCm() - kRangeCm) > 0.5f) return;
        if (!EyeAbove(player, g.eye)) return Invalid("the height of the host's view over the NavMesh did not read");
        g.analysing = E::StartMasterAnalysis(player);
        if (!g.analysing) return Invalid("the master submix's spectral analysis did not start");
        Info("arm walls: range %.0f cm, voice.walls %s", kRangeCm, VC::Walls() ? "on" : "off");
        return Go(Step::Search, now);
    }
    if (!here) return Invalid("the speaker's puppet or the host's own body ended");
    if (now - g.stepMs > kStepBoundMs) return Invalid("a step at %s did not end within %.0f s", PlaceName(), kStepBoundMs / 1000.0);
    V head{};
    if (!rp->TryGetHeadPosition(head)) return;
    float magnitude = 0.f;
    const bool have = E::ReadMasterMagnitude(player, ToneHz(), magnitude);

    switch (g.step) {
    case Step::Search:
        Search(player, emitter, head, now);
        return;
    case Step::Land: {
        V body{};
        if (E::TryGetActorLocation(player, body) && Flat(body, g.stood) <= kStoodCm &&
            Flat(E::GetCameraLocation(), g.stood) <= kStoodCm)   // the camera follows a frame later
            Arrive(player, emitter, head, now);
        else if (now - g.stepMs > kLandBoundMs) Invalid("the host did not land at %s", PlaceName());
        return;
    }
    case Step::Baseline:
        if (!have || st.open || now - g.closedMs < kTailMs) return;
        g.reads.push_back(magnitude);
        if (g.reads.size() < kBaselineReads) return;
        g.baseline = *std::max_element(g.reads.begin(), g.reads.end());
        g.spurtId = st.spurtsOpened;   // a spurt already open is not judged
        g.spurts = 0;
        g.collecting = false;
        Go(Step::Level, now);
        return;
    case Step::Level:
        if (!g.collecting) {
            if (!st.open || st.spurtsOpened <= g.spurtId) return;
            if (st.radioSpurt) return Invalid("the speaker's spurt is a radio one: this arm measures a voice with a place");
            g.spurtId = st.spurtsOpened;
            g.collecting = true;
        }
        if (have && st.open && st.spurtFrames >= kFromFrame && st.spurtFrames <= kToFrame) g.reads.push_back(magnitude);
        if (st.open && st.spurtFrames <= kToFrame) return;
        g.collecting = false;
        if (++g.spurts < kSpurts) return;
        if (g.reads.size() < kMinReads) return Invalid("only %zu readings of the voice at %s", g.reads.size(), PlaceName());
        JudgeLevel(player, head, now);
        return;
    case Step::OffWait:
        if (!VC::Walls()) Go(Step::Baseline, now);
        return;
    case Step::Wait:
        return;
    }
}

void WallsProbeTick() {
    const double now = NowMs();
    if (p.startMs == 0) p.startMs = now;
    void* const player = coop::players::Registry::Get().Local();
    if (p.step == Probe::Wait) {
        if (!coop::host_world_settle::Settled() || !player || !R::IsLive(player) || !D::EnsureResolved()) {
            if (now - p.startMs > kProbeBoundMs)
                Invalid("no settled world with a player and the door class within %.0f s", kProbeBoundMs / 1000.0);
            return;
        }
        if (!Geometry() || !PassingSpeaker()) return;
        if (!EyeAbove(player, p.eye)) return Invalid("the height of the host's view over the NavMesh did not read");
        ListDoors();
        p.step = Probe::Doors;
        return;
    }
    if (!player || !R::IsLive(player)) return Invalid("the host's own body ended");
    if (p.step == Probe::Doors) return TryDoor(player, now);

    void* const door = p.door.Get();
    if (!door) return Invalid("p3: the door ended while it opened");
    bool open = false;
    if (!D::TryReadOpen(door, open) || !open) {
        if (now - p.openMs > kDoorBoundMs) Invalid("p3: the door did not reach open within %.0f s", kDoorBoundMs / 1000.0);
        return;
    }
    void* ignore[1] = {player};
    const float value = VW::Ask(player, p.a, p.b, ignore, 1);
    Info("p3: the open door reads %.2f", value);
    if (value > p.closed * kDoorOpenShare)
        return Fail("p3: the open door reads %.2f, over half of the %.2f it read closed", value, p.closed);
    Cost(player, value);
}

void WallsRestore() {
    if (g.rangeSet) coop::config::ResetValue(::coop::config_registry::rows::voice_distance_cm);
    if (g.wallsOff) coop::config::ResetServerRowForSession(::coop::config_registry::rows::voice_walls.row);
    g.rangeSet = g.wallsOff = false;
    if (!g.analysing) return;
    g.analysing = false;
    if (void* const player = coop::players::Registry::Get().Local()) E::StopMasterAnalysis(player);
}

void WallsReset() {
    WallsRestore();
    g = State{};
    p = ProbeState{};
}

}  // namespace coop::dev::voice_engine_drill::detail
