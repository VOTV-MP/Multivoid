// harness/autotest/autotest_spill_sponge.cpp -- TEST-ONLY: the grime twin arms' sponge (config spill_drill; the arms are
// autotest_grime_twin.cpp and autotest_grime_class.cpp).
//
// The arms stage the falling body's twin marks as step G does (autotest_spill_world.cpp) and clean them with the game's own verb:
// a peer walks with the director to a stand beside the place, holds a sponge, turns its view until the player's own trace
// lands on the place, and clicks the sponge's own playerHandUse_LMB (the sponge wet, as a dip leaves it); when the trace names a
// prop (a gib lying on the marks) the peer walks to another stand round the place and aims again. Every area clean the
// game makes, the sponge's 15 cm sphere included, lowers the decals of one place together, each by its own class's strength.
// Every wait ends on an event; a bound says INVALID. The staging runs on whichever peer holds the sponge.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/player/hand_item.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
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
#include <utility>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace B = ue_wrap::bucket;
namespace G = ue_wrap::grime;
namespace HB = coop::hand_item;
namespace HR = ue_wrap::hit_result;
namespace R = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;

constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr float kAimCm = 10.f;      // the player's trace lands this near the place: the sponge cleans a 15 cm sphere round it
constexpr float kStandCm = 100.f;   // the director's walk ends this near the place, flat: inside the player's reach
constexpr int kWalkBoundS = 60;     // the director's own deadline for a walk of a few metres
constexpr int kAimBoundS = 10;      // the player stands in reach, so the nearest poses of the fan name the place
constexpr int kHandBoundS = 10;     // the sponge stands in the hand within a tick or two of the pickup
constexpr int kStrokeBoundS = 3;    // a click's stroke lands 0.25 s after it
constexpr int kDeadClicks = 6;      // clicks in a row that moved no mark: the player steps to another stand past a prop, else INVALID
constexpr float kStepReachCm = 50.f;   // a walk to a checked stand ends this near it
constexpr float kSameStandCm = 50.f;   // a ring point this near a stand already tried is that stand
constexpr int kMaxStands = 8;       // the ring's points, the first stand's own included: the stands a blocked sponge tries, at most 7 new
constexpr float kStandStepRad = 0.78539816f;   // 45 degrees: the bearing moves on this much for each next stand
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

// The prop (Aprop_C or below) the player's own trace blocks on, as a gib of the falling body does when it lies on the marks; null
// when it names none. Game thread.
void* TracedProp() {
    HR::Hit h;
    void* const me = Me();
    return me && HR::ReadField(me, L"hitResult", &h) && h.blocking && h.actor && SR::IsPropClass(R::ClassOf(h.actor)) ? h.actor : nullptr;
}

bool NamesProp() { return TracedProp() != nullptr; }

// The view turned, a pose of the director's fan at a time, until the player's own trace lands within kAimCm of `at`; with
// `pastProp` the trace must also name no prop, so the cursor goes round one lying on the place. False when the fan holds every
// pose or the bound passes first.
bool AimAt(const ue_wrap::FVector& at, bool pastProp) {
    coop::director::AimFan fan;
    bool failed = false;
    const bool aimed = WaitFor([&] {
        HR::Hit h;
        void* const me = Me();
        bool on = false;
        if (me && HR::ReadField(me, L"hitResult", &h) && h.blocking) {
            const float dx = h.location.X - at.X, dy = h.location.Y - at.Y, dz = h.location.Z - at.Z;
            on = dx * dx + dy * dy + dz * dz <= kAimCm * kAimCm && !(pastProp && NamesProp());
        }
        const auto st = fan.Tick(me, at, on);
        failed = st == coop::director::AimFan::State::Failed;
        return st != coop::director::AimFan::State::Working;
    }, kAimBoundS);
    return aimed && !failed;
}

// This peer walked by the director (never a teleport) to within `reachCm` of `to`, flat, over the NavMesh. The walk comes first:
// it drops what the hand holds when it starts. `through`, when given and still standing, is the prop the walk is about: the
// director's blocker delete leaves it standing (director.h, StartBackgroundWalk). False with the reason when it does not start or
// does not arrive.
bool WalkTo(const ue_wrap::FVector& to, float reachCm, std::string& why, const ue_wrap::CachedObjRef* through = nullptr) {
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    OnGameThread([&] {
        walk = coop::director::StartBackgroundWalk(to, reachCm, kWalkBoundS, false, through ? through->Get() : nullptr);
    });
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

// A sponge this peer spawned and holds, standing in its hand. False with the reason.
bool HoldInHand(std::string& why) {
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

// A prop a trace named at a stand, held to see that no walk of this leg removes it.
struct Traced {
    ue_wrap::CachedObjRef ref;
    std::wstring cls;
};

// The stands a blocked sponge has tried round one place, the walls of its search, and what its traces named.
struct Stands {
    std::vector<ue_wrap::FVector> tried;   // the stand the player was at first, then each ring point walked to
    std::vector<Traced> props;             // each prop a trace named, in the order it was named
    float bearing = 0.f;                   // the last bearing a ring was asked on, from the place
    int asked = 0;                         // rings asked, at most kMaxStands
    bool begun = false;
    std::string first;                     // what the trace named at the first stand
    std::string last;                      // what it named at the last stand tried
};

// The next stand round `spot`: the ring of kStandCm at the place's own floor height, on the bearing of the last one plus 45 degrees
// (the first bearing: from the place to the player's stand, plus 45), the first point that passes the director's stand check and
// lies kSameStandCm or more from every stand tried. False with `why` when no ring has one. Game thread.
bool NextStand(const Row& spot, Stands& s, ue_wrap::FVector& stand, std::string& why) {
    void* const me = Me();
    ue_wrap::FVector now{};
    if (!me || !E::TryGetActorLocation(me, now)) {
        why = "the player's own place could not be read";
        return false;
    }
    if (!s.begun) {
        s.begun = true;
        s.tried.push_back(now);
        s.bearing = std::atan2(now.Y - spot.at.Y, now.X - spot.at.X);
    }
    why = "every stand of the ring was tried";
    while (s.asked < kMaxStands) {
        ++s.asked;
        s.bearing += kStandStepRad;
        const char* refusal = "";
        ue_wrap::FVector p{};
        if (!coop::director::RingStand(me, spot.at, kStandCm, std::cos(s.bearing), std::sin(s.bearing), spot.at.Z, nullptr, &p, &refusal)) {
            why = refusal;
            return false;
        }
        bool seen = false;
        for (const ue_wrap::FVector& t : s.tried)
            if (std::hypot(p.X - t.X, p.Y - t.Y) < kSameStandCm) seen = true;
        if (seen) continue;
        s.tried.push_back(p);
        stand = p;
        return true;
    }
    return false;
}

// The prop the player's trace names now, kept when it is new. Game thread.
void NoteProp(Stands& s) {
    void* const p = TracedProp();
    if (!p) return;
    for (const Traced& t : s.props)
        if (t.ref.Raw() == p) return;
    Traced t;
    t.ref.Set(p);
    t.cls = R::ClassNameOf(p);
    s.props.push_back(std::move(t));
}

// Every prop a trace named is still standing after the walk to stand number `at`: the walk is the director's, which deletes a prop
// that holds a walker unless it is the one the walk is about, and a stroke made past a prop that was cleared away, not walked
// round, would be one this leg must not count. Says each prop in the log; false with `why` when one is gone.
bool PropsStanding(const Stands& s, size_t at, std::string& why) {
    bool standing = true;
    OnGameThread([&] {
        for (const Traced& t : s.props) {
            char text[200];
            std::snprintf(text, sizeof(text), "the %ls the player's trace named", t.cls.c_str());
            if (t.ref.Alive()) {
                UE_LOGI("spill-drill: stand %zu: %s is still standing after the walk", at, text);
            } else if (standing) {
                standing = false;
                why = std::string(text) + " is gone after the walk to stand " + std::to_string(at) +
                      ": the director's walk removed it, so the arm no longer tests a stroke past a prop";
            }
        }
    });
    return standing;
}

enum class Step { Ready, Blocked, Failed };

// The strokes made ready from `stand`: this peer walked there by the director, holds a sponge again (a walk drops the hand), and
// turned its view to a pose whose trace lands on the place and names no prop. Blocked: no pose of the fan did. Failed: a walk or
// the hold did not go, or a prop the trace named is gone after the walk; `why` says which. The walk leaves the prop traced last
// standing (its `through`), and the walks' own detour takes the player round it.
Step StrokeFromStand(const Row& spot, const ue_wrap::FVector& stand, const Stands& s, std::string& why) {
    if (!WalkTo(stand, kStepReachCm, why, s.props.empty() ? nullptr : &s.props.back().ref)) return Step::Failed;
    if (!PropsStanding(s, s.tried.size() - 1, why) || !HoldInHand(why)) return Step::Failed;
    return AimAt(spot.at, true) ? Step::Ready : Step::Blocked;
}

// `cause` (six clicks moved no mark, or the first aim never landed) and the player's trace names a prop: a player steps aside. The
// director walks this peer to the next stand round the place and the view is aimed again, stand after stand until one has a line to
// the place past the prop. False with the arm's INVALID text, led by `cause`, when the trace names no prop, a walk or the hold fails,
// a prop a trace named is gone after a walk, or every stand tried is blocked.
bool StepAside(const Row& spot, Stands& s, const std::string& cause, std::string& why) {
    bool prop = false;
    OnGameThread([&] {
        prop = NamesProp();
        NoteProp(s);
        if (prop && s.first.empty()) s.first = TraceText(spot);
        if (!prop) why = cause + ": " + TraceText(spot);
    });
    if (!prop) return false;
    for (;;) {
        ue_wrap::FVector stand{};
        bool found = false;
        std::string none;
        OnGameThread([&] { found = NextStand(spot, s, stand, none); });
        if (!found) {
            why = cause + ": " + s.first + "; " +
                  std::to_string(s.tried.empty() ? 0 : s.tried.size() - 1) + " other stand(s) round the place were tried, none with a line to it past a prop" +
                  (s.last.empty() ? "" : " (the last trace: " + s.last + ")") + " -- " + none;
            return false;
        }
        const Step r = StrokeFromStand(spot, stand, s, why);
        if (r == Step::Ready) return true;
        if (r == Step::Failed) {
            why = cause + "; stepping aside, " + why;
            return false;
        }
        OnGameThread([&] {
            s.last = TraceText(spot);
            NoteProp(s);
        });
    }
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

// The sponge held and aimed at the place. A prop lying on the marks (a gib of the falling body) can block the first aim as it
// blocks a stroke, so the player steps aside the same way (gt8 red_mid_join_born: a prop_bloodGib_C 19 cm from the place).
bool StageSponge(const Row& spot, std::string& why) {
    if (!WalkTo(spot.at, kStandCm, why) || !HoldInHand(why)) return false;
    if (AimAt(spot.at, false)) return true;
    Stands stands;
    return StepAside(spot, stands, "the view never turned until the player's trace landed on the place", why);
}

bool StrokeUntil(const Row& spot, const std::function<bool()>& done, std::string& why, const std::function<void()>& onStroke) {
    if (!Wet()) {
        why = "the sponge's enterWater did not run";
        return false;
    }
    int dead = 0;
    Stands stands;   // the stands a block has tried, over the whole run of strokes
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
            if (!StepAside(spot, stands, std::to_string(kDeadClicks) + " clicks of the sponge moved no mark", why)) return false;
            dead = 0;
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
