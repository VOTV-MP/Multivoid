// harness/autotest/autotest_spill_sponge.cpp -- TEST-ONLY: the grime twin arms' sponge (config spill_drill; the arms are
// autotest_grime_twin.cpp and autotest_grime_class.cpp).
//
// The arms stage the falling body's twin marks as step G does (autotest_spill_world.cpp) and clean them with the game's own verb:
// a peer walks with the director to a stand beside the place, holds a sponge, turns its view until the player's own trace
// lands on the place, and clicks the sponge's own playerHandUse_LMB (the sponge wet, as a dip leaves it). Every area clean the
// game makes, the sponge's 15 cm sphere included, lowers the decals of one place together, each by its own class's strength.
// Every wait ends on an event; a bound says INVALID. The staging runs on whichever peer holds the sponge.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/player/hand_item.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace B = ue_wrap::bucket;
namespace G = ue_wrap::grime;
namespace HB = coop::hand_item;
namespace HR = ue_wrap::hit_result;
namespace R = ue_wrap::reflection;

constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr float kAimCm = 10.f;      // the player's trace lands this near the place: the sponge cleans a 15 cm sphere round it
constexpr float kStandCm = 100.f;   // the director's walk ends this near the place, flat: inside the player's reach
constexpr int kWalkBoundS = 60;     // the director's own deadline for a walk of a few metres
constexpr int kAimBoundS = 10;      // the player stands in reach, so the nearest poses of the fan name the place
constexpr int kHandBoundS = 10;     // the sponge stands in the hand within a tick or two of the pickup
constexpr int kStrokeBoundS = 3;    // a click's stroke lands 0.25 s after it
constexpr int kDeadClicks = 6;      // clicks in a row that moved no mark end the arm INVALID
constexpr int kMaxClicks = 400;
constexpr float kMovedProcess = 0.001f;

// The host's marks at `r`'s place, `r` among them.
size_t Twins(const std::vector<Row>& rows, const Row& r) {
    size_t n = 0;
    for (const Row& o : rows) {
        const float dx = o.at.X - r.at.X, dy = o.at.Y - r.at.Y, dz = o.at.Z - r.at.Z;
        if (o.cls == r.cls && dx * dx + dy * dy + dz * dz <= kSpotCm * kSpotCm) ++n;
    }
    return n;
}

// The marks at `r`'s place as a click moves them: how many stand and their dirt together.
struct Sig {
    size_t n = 0;
    float sum = 0.f;
};

Sig SigAt(const Row& r) {
    Sig s;
    for (void* d : AtSpot(r)) {
        float p = 0.f;
        ++s.n;
        if (G::ReadProcess(d, p)) s.sum += p;
    }
    return s;
}

bool Moved(const Sig& a, const Sig& b) { return a.n != b.n || std::fabs(a.sum - b.sum) > kMovedProcess; }

// The player's own trace: where it lands and what it names, for the INVALID that says why a click moved nothing.
std::string TraceText(const Row& spot) {
    HR::Hit h;
    void* const me = Me();
    if (!me || !HR::ReadField(me, L"hitResult", &h) || !h.blocking) return "the player's trace blocks on nothing";
    const float dx = h.location.X - spot.at.X, dy = h.location.Y - spot.at.Y, dz = h.location.Z - spot.at.Z;
    char text[240];
    std::snprintf(text, sizeof(text), "the player's trace names %ls at (%.0f %.0f %.0f), %.0f cm from the place",
                  h.actor ? R::ClassNameOf(h.actor).c_str() : L"(nothing)", static_cast<double>(h.location.X),
                  static_cast<double>(h.location.Y), static_cast<double>(h.location.Z),
                  static_cast<double>(std::sqrt(dx * dx + dy * dy + dz * dz)));
    return text;
}

// This peer walked by the director (never a teleport) to within kStandCm of `spot`, flat, over the NavMesh. The walk comes first:
// it drops what the hand holds when it starts. False with the reason when it does not start or does not arrive.
bool WalkToStand(const Row& spot, std::string& why) {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    OnGameThread([&] { walk = coop::director::StartBackgroundWalk(spot.at, kStandCm, kWalkBoundS); });
    if (!walk) {
        why = "the director's walk to the stand beside the marks did not start";
        return false;
    }
    if (!WaitFor([&] { return walk->state.load() != 0; }, kWalkBoundS + kHandBoundS)) {
        coop::director::CancelBackgroundWalk(*walk);
        why = "the director's walk to the stand beside the marks never reported";
        return false;
    }
    if (walk->state.load() != 1) {
        why = "the director's walk to the stand beside the marks did not arrive";
        return false;
    }
    return true;
}

// The sponge wet, by its own enterWater(water): the BP sets `power` to 1 and never reads `water` (prop_sponge.cpp:503-509 enters
// the ubergraph at 4082, which falls to Label_4058, `power = 1`; enteredTheWater at :669 is an empty event and sets nothing). A
// sponge strokes only while `power` is above zero, which a dip sets and each stroke wears down.
bool Wet() {
    bool ran = false;
    OnGameThread([&] {
        void* const hand = HB::LocalHandActor();
        void* const fn = hand && R::ClassNameOf(hand) == kSpongeCls ? R::FindDispatchFunctionCached(R::ClassOf(hand), L"enterWater") : nullptr;
        ue_wrap::ParamFrame f(fn);
        ran = fn && f.valid() && f.Set<void*>(L"water", nullptr) && ue_wrap::Call(hand, f);
    });
    return ran;
}

// One left click of the held sponge, its own verb.
bool Click() {
    bool ran = false;
    OnGameThread([&] {
        void* const hand = HB::LocalHandActor();
        void* const me = Me();
        ran = hand && me && R::ClassNameOf(hand) == kSpongeCls && B::CallHandUseLmb(hand, me);
    });
    return ran;
}

// The sponge's own release of the left click, which ends a click's wait for a wet sponge.
void Release() {
    OnGameThread([&] {
        void* const hand = HB::LocalHandActor();
        void* const me = Me();
        void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandRelease_LMB") : nullptr;
        ue_wrap::ParamFrame f(fn);
        if (me && fn && f.valid() && f.Set<void*>(L"player", me)) ue_wrap::Call(hand, f);
    });
}

}  // namespace

const Row* PickSpot(const std::vector<Row>& rows, size_t& twins) {
    const Row* spot = nullptr;
    twins = 0;
    for (const Row& r : rows)
        if (Twins(rows, r) > twins) {
            twins = Twins(rows, r);
            spot = &r;
        }
    return spot;
}

std::vector<void*> AtSpot(const Row& r) {
    std::vector<void*> out;
    for (void* d : Decals(r.cls.c_str())) {
        ue_wrap::FVector l{};
        if (!E::TryGetActorLocation(d, l)) continue;
        const float dx = l.X - r.at.X, dy = l.Y - r.at.Y, dz = l.Z - r.at.Z;
        if (dx * dx + dy * dy + dz * dz <= kSpotCm * kSpotCm) out.push_back(d);
    }
    return out;
}

std::vector<float> ValuesAt(const Row& r) {
    std::vector<float> v;
    for (void* d : AtSpot(r)) {
        float p = 0.f;
        if (G::ReadProcess(d, p)) v.push_back(p);
    }
    std::sort(v.begin(), v.end(), std::greater<float>());
    return v;
}

std::string Text(const std::vector<float>& v, const char* sep) {
    std::string out;
    char num[32];
    for (const float f : v) {
        std::snprintf(num, sizeof(num), "%.1f", static_cast<double>(f));
        out += (out.empty() ? "" : sep) + std::string(num);
    }
    return out;
}

bool StageSponge(const Row& spot, std::string& why) {
    if (!WalkToStand(spot, why)) return false;
    if (!HoldSponge()) {
        why = "this peer could not spawn and hold a sponge";
        return false;
    }
    if (!WaitFor([&] {
            void* const hand = HB::LocalHandActor();
            return hand && R::ClassNameOf(hand) == kSpongeCls;
        }, kHandBoundS)) {
        why = "the sponge never stood in this peer's hand";
        return false;
    }
    coop::director::AimFan fan;
    bool failed = false;
    const bool aimed = WaitFor([&] {
        HR::Hit h;
        void* const me = Me();
        bool on = false;
        if (me && HR::ReadField(me, L"hitResult", &h) && h.blocking) {
            const float dx = h.location.X - spot.at.X, dy = h.location.Y - spot.at.Y, dz = h.location.Z - spot.at.Z;
            on = dx * dx + dy * dy + dz * dz <= kAimCm * kAimCm;
        }
        const auto st = fan.Tick(me, spot.at, on);
        failed = st == coop::director::AimFan::State::Failed;
        return st != coop::director::AimFan::State::Working;
    }, kAimBoundS);
    if (!aimed || failed) {
        OnGameThread([&] { why = "the view never turned until the player's trace landed on the place: " + TraceText(spot); });
        return false;
    }
    return true;
}

bool StrokeUntil(const Row& spot, const std::function<bool()>& done, std::string& why, const std::function<void()>& onStroke) {
    if (!Wet()) {
        why = "the sponge's enterWater did not run";
        return false;
    }
    int dead = 0;
    for (int click = 0; click < kMaxClicks; ++click) {
        bool finished = false;
        Sig before;
        OnGameThread([&] {
            finished = done();
            before = SigAt(spot);
        });
        if (finished) return true;
        if (!Click()) {
            why = "the sponge's left click did not run";
            return false;
        }
        const bool moved = WaitFor([&] {
            const bool m = Moved(before, SigAt(spot));
            if (m && onStroke) onStroke();
            return m;
        }, kStrokeBoundS);
        Release();
        dead = moved ? 0 : dead + 1;
        if (dead >= kDeadClicks) {
            OnGameThread([&] { why = std::to_string(kDeadClicks) + " clicks of the sponge moved no mark: " + TraceText(spot); });
            return false;
        }
        if (!moved && !Wet()) {
            why = "the sponge's enterWater did not run";
            return false;
        }
    }
    why = "the sponge's clicks did not finish within " + std::to_string(kMaxClicks);
    return false;
}

bool StrokeOnce(const Row& spot, std::string& why) {
    int strokes = 0;
    return StrokeUntil(spot, [&] { return strokes >= 1; }, why, [&] { ++strokes; });
}

}  // namespace harness::autotest::spill_drill
