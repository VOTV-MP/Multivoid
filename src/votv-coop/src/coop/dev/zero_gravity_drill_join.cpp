// coop/dev/zero_gravity_drill_join.cpp -- the zero gravity drill's join arm: the host fires the event as a guest
// arrives; the guest keeps what it sees of the show and the float, walks among the floaters, throws one, and at
// the event's end reports; the host judges. See zero_gravity_drill.h.

#include "zero_gravity_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/world/zero_gravity.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <memory>
#include <vector>

namespace coop::dev::zero_gravity_drill::detail {
namespace {

namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace PD = coop::prop_drive_host;
namespace ZG = coop::zero_gravity;

constexpr uint64_t kLateMs = 10000;        // an arrival or a throw closer to the end than this measures nothing
constexpr uint64_t kCountMs = 1000;
constexpr uint64_t kClaimsMs = 200;
constexpr uint64_t kReachWaitMs = 15000;
constexpr uint64_t kPickMs = 250;
constexpr uint32_t kHoldTicks = 30;
constexpr uint32_t kFloatAtLeast = 100;
constexpr float    kWalkCm = 1000.f;
constexpr float    kHalfHeightCm = 85.f;
constexpr float    kReachCm = 220.f;
constexpr float    kShownFull = 0.9f;

// The guest's report: what it saw, then in bits 8-11 the throw leg and in 12-15 why it measured nothing.
constexpr uint32_t kSawShip = 1, kSawLight = 2, kSawHum = 4, kStayed = 8, kLate = 16;
enum class Thrown : uint32_t { NotMeasured, Back, Never };
enum class NoThrow : uint32_t { None, NothingInReach, GrabFailed, ThrowFailed, NeverLetGo, TooLate, EndedFirst };

const char* NoThrowText(uint32_t why) {
    static const char* const kText[] = {
        "no reason",
        "no gathered light prop came within reach",
        "the grab did not take the prop",
        "the throw did not run",
        "the host's row never let the grabbed prop go",
        "thrown less than 10 s before the event ended",
        "the event ended before the throw",
    };
    return why < sizeof(kText) / sizeof(kText[0]) ? kText[why] : "an unnamed reason";
}

// The guest's steps; Legs: no leg left to run, the end is waited for.
enum class Step : uint8_t { First, Walk, Reach, Grab, Hold, Legs };

struct Join {
    // the host
    bool     fired = false, ended = false, walking = false, walkChecked = false;
    int      walkArrived = -1;
    uint64_t claimsMs = 0;
    uint32_t streamed = 0;
    // the guest
    Step     step = Step::First;
    uint32_t saw = 0, most = 0, ticks = 0;
    uint64_t countedMs = 0, sinceMs = 0, pickedMs = 0, thrownMs = 0;
    bool     unparked = false, back = false;
    NoThrow  noThrow = NoThrow::None;
    std::shared_ptr<DR::BackgroundWalk> walk;
    std::unique_ptr<DR::AimedGrab> grab;
    ue_wrap::CachedObjRef prop;   // the one it throws
};

Join g;

// -- the host --------------------------------------------------------------------------------------------------

// While the guest walks, none of the event's rows may be the guest's.
void CheckClaims(const Tick& t) {
    g.claimsMs = t.ms;
    static std::vector<ZG::Gathered> list;
    if (!ZG::ReadGathered(list)) return;
    g.walkChecked = true;
    for (const ZG::Gathered& e : list)
        if (PD::ClientSyncerOf(e.eid) != 0)
            return Fail(t, "the walk: a guest's walk moved a floating prop (eid=%u)", e.eid);
}

void Judge(const Tick& t, uint32_t report) {
    constexpr uint32_t kShow = kSawShip | kSawLight | kSawHum;
    const uint32_t thrown = (report >> 8) & 0xFu, why = (report >> 12) & 0xFu;
    if (report & kLate) return InvalidArm(t.arm, "the guest arrived less than 10 s before the event ended, or after it");
    if ((report & kShow) != kShow)
        return Fail(t, "the show: on the guest the ship over 0.9 %d, the light on %d, the hum on %d",
                    report & kSawShip ? 1 : 0, report & kSawLight ? 1 : 0, report & kSawHum ? 1 : 0);
    if (g.streamed < kFloatAtLeast)
        return Fail(t, "the float: at most %u prop(s) of the event streamed to the guest", g.streamed);
    if (report & kStayed) return Fail(t, "the show stayed: the guest's light or hum was on after the end");
    if (thrown == static_cast<uint32_t>(Thrown::Never))
        return Fail(t, "the thrown prop: the host's row never came back to it");
    const char* const walk = g.walkArrived == 0 ? "INVALID: the walk did not arrive"
                             : !g.walkChecked ? "INVALID: not walked while the props floated" : "held";
    const bool back = thrown == static_cast<uint32_t>(Thrown::Back);
    Pass(t, "the show, %u prop(s) streamed; walk leg %s; throw leg %s%s", g.streamed, walk, back ? "held" : "INVALID: ",
         back ? "" : NoThrowText(why));
}

// -- the guest -------------------------------------------------------------------------------------------------

// What the guest keeps from its arrival to the end's word: the show, the props streamed to it, and whether the
// host's stream let the thrown prop go and took it again.
void Watch(const Tick& t) {
    const Event ev = ReadEvent();
    if (ev.shown > kShownFull) g.saw |= kSawShip;
    if (ev.light) g.saw |= kSawLight;
    if (ev.hum) g.saw |= kSawHum;
    if (t.ms - g.countedMs >= kCountMs) {
        g.countedMs = t.ms;
        uint32_t parked = 0;
        EachProp([&](uint32_t id, void* actor, const ue_wrap::FVector&) {
            if (Noted(id) && coop::prop_drive_stream::IsParked(actor)) ++parked;
        });
        if (parked > g.most) g.most = parked;
    }
    if (g.step != Step::Hold && !g.thrownMs) return;
    void* const prop = g.prop.Get();
    if (!prop) return;
    if (!coop::prop_drive_stream::IsParked(prop)) {
        g.unparked = true;
    } else if (g.unparked && g.thrownMs && !g.back) {
        g.back = true;
        UE_LOGI("[AGRAV] client: ms=%llu the host's row is back on the thrown prop", static_cast<unsigned long long>(t.ms));
    }
}

// The nearest gathered light prop within the hand's reach and in sight; null with none.
void* NearestInReach(const Tick& t) {
    namespace P = ue_wrap::prop;
    const ue_wrap::FVector eye = E::GetCameraLocation();
    void* best = nullptr;
    float bestCm = kReachCm;
    EachProp([&](uint32_t id, void* actor, const ue_wrap::FVector& at) {
        const float cm = Dist(at, eye);
        if (cm >= bestCm || !Noted(id) || !coop::prop_drive_stream::IsParked(actor)) return;
        if (P::IsHeavy(actor) || P::IsStatic(actor) || P::IsFrozen(actor) || !DR::InSight(t.me, eye, actor)) return;
        best = actor;
        bestCm = cm;
    });
    return best;
}

void ToReach(const Tick& t) {
    g.sinceMs = t.ms;
    g.step = Step::Reach;
}

void StartWalk(const Tick& t) {
    ue_wrap::FVector stand{};
    const char* why = "";
    if (!DR::RingStand(t.me, t.at, kWalkCm, 1.f, 0.f, t.at.Z - kHalfHeightCm, nullptr, &stand, &why)) {
        UE_LOGW("[AGRAV] client: no stand 10 m away: %s", why);
        Send(Word::WalkEnd, 0);
        return ToReach(t);
    }
    UE_LOGI("[AGRAV] client: walking to (%.0f,%.0f,%.0f) among the floaters", stand.X, stand.Y, stand.Z);
    Send(Word::WalkBegin, 0);
    g.walk = DR::StartBackgroundWalk(stand, 150.f, 60, /*carry=*/false, nullptr, /*straight=*/false,
                                     /*walkFromHere=*/true);
    g.step = Step::Walk;
}

void Hold(const Tick& t) {
    if (++g.ticks < kHoldTicks) return;
    g.step = Step::Legs;
    void* const prop = g.prop.Get();
    DR::Throw thrown;
    const char* why = "the prop died in the hand";
    if (!prop || !DR::ThrowGrabbed(t.me, prop, thrown, why)) {
        UE_LOGW("[AGRAV] client: the throw failed: %s", why);
        g.noThrow = NoThrow::ThrowFailed;
        return;
    }
    g.thrownMs = t.ms;
    UE_LOGI("[AGRAV] client: ms=%llu threw a floating prop at (%.0f,%.0f,%.0f)", static_cast<unsigned long long>(t.ms),
            thrown.velocity.X, thrown.velocity.Y, thrown.velocity.Z);
}

}  // namespace

void JoinHostTick(const Tick& t) {
    coop::net::Session& s = *t.session;
    if (!g.fired) {
        if (!g_run.sinceMs) g_run.sinceMs = t.ms;
        if (!s.IsSlotConnected(1)) {
            if (t.ms - g_run.sinceMs >= kPeerMs) InvalidArm(t.arm, "no guest connected");
            return;
        }
        if (s.IsSlotWorldReady(1))
            return InvalidArm(t.arm, "the guest's world was ready before the event could be fired");
        g.fired = Fire(t);
        return;
    }
    if (g.ended) {
        if (t.ms - g_run.sinceMs >= kAnswerMs) InvalidArm(t.arm, "the guest did not report");
        return;
    }
    if (g.walking && t.ms - g.claimsMs >= kClaimsMs) CheckClaims(t);
    if (g_run.over) return;
    if (ZG::SeenCounts().ends <= g_run.base.ends) return BoundEvent(t);
    // The end's cue was sent before this: the guest's counts cannot change once it has the word.
    Send(Word::Ended, 0);
    g_run.sinceMs = t.ms;
    g.ended = true;
}

void JoinHostWord(const Tick& t, Word word, uint32_t value) {
    switch (word) {
    case Word::WalkBegin: g.walking = true; return;
    case Word::WalkEnd:
        g.walking = false;
        g.walkArrived = static_cast<int>(value);
        return;
    case Word::Streamed:  g.streamed = value; return;
    case Word::Report:    return Judge(t, value);
    default:              return;
    }
}

void JoinGuestTick(const Tick& t) {
    Watch(t);
    switch (g.step) {
    case Step::First:
        return StartWalk(t);
    case Step::Walk: {
        const int state = g.walk ? g.walk->state.load() : 2;
        if (state == 0) return;
        Send(Word::WalkEnd, state == 1 ? 1u : 0u);
        g.walk.reset();
        return ToReach(t);
    }
    case Step::Reach: {
        if (t.ms - g.sinceMs >= kReachWaitMs) {
            g.noThrow = NoThrow::NothingInReach;
            g.step = Step::Legs;
            return;
        }
        if (t.ms - g.pickedMs < kPickMs) return;
        g.pickedMs = t.ms;
        void* const prop = NearestInReach(t);
        if (!prop) return;
        g.prop.Set(prop);
        g.grab = std::make_unique<DR::AimedGrab>(t.me, prop);
        g.step = Step::Grab;
        return;
    }
    case Step::Grab: {
        const DR::GrabState state = g.grab->Tick();
        if (state == DR::GrabState::Working) return;
        if (state == DR::GrabState::Failed) {
            UE_LOGW("[AGRAV] client: the grab failed: %s", g.grab->Why());
            g.noThrow = NoThrow::GrabFailed;
            g.step = Step::Legs;
            return;
        }
        g.ticks = 0;
        g.step = Step::Hold;
        return;
    }
    case Step::Hold:
        return Hold(t);
    case Step::Legs:
        return;
    }
}

void JoinGuestEnded(const Tick& t) {
    const Event ev = ReadEvent();
    Thrown thrown = Thrown::NotMeasured;
    NoThrow why = g.noThrow != NoThrow::None ? g.noThrow : NoThrow::EndedFirst;
    if (g.thrownMs) {
        if (g.back) thrown = Thrown::Back;
        else if (!g.unparked) why = NoThrow::NeverLetGo;
        else if (t.ms - g.thrownMs < kLateMs) why = NoThrow::TooLate;
        else thrown = Thrown::Never;
    }
    uint32_t report = g.saw;
    if (ev.light || ev.hum) report |= kStayed;
    if (!t.arrivedMs || t.ms - t.arrivedMs < kLateMs) report |= kLate;
    report |= (static_cast<uint32_t>(thrown) << 8) | (static_cast<uint32_t>(why) << 12);
    Send(Word::Streamed, g.most);
    Send(Word::Report, report);
    UE_LOGI("[AGRAV] client: the event's end is in: report 0x%x, %u prop(s) streamed at the most", report, g.most);
    JoinReset();
    g_run.over = true;
}

void JoinReset() {
    if (g.walk) DR::CancelBackgroundWalk(*g.walk);
    g = Join{};
}

}  // namespace coop::dev::zero_gravity_drill::detail
