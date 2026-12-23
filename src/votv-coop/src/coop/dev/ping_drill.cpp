// coop/dev/ping_drill.cpp -- see coop/dev/ping_drill.h.

#include "coop/dev/ping_drill.h"

#include "ping_drill_detail.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/ping_marks.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>

namespace coop::dev::ping_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace DC = coop::dev::drill_chat;
namespace CP = coop::ping;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace N  = coop::net;

constexpr const char* kTag = "ping";
// The chat lines that pass the turn.
constexpr const char* kWatching = "ping-drill client watching";
constexpr const char* kGo = "ping-drill go";
constexpr const char* kSentOne = "ping-drill sent 1";
constexpr const char* kAsks = "ping-drill asks sent";
constexpr const char* kHostPinged = "ping-drill host pinged";
constexpr const char* kLeaving = "ping-drill leaving";
constexpr int kStandTicks = 30;   // a widget's geometry is painted a frame or two after it is placed
constexpr float kPlaceSlackPx = 4.f;
constexpr float kLookDownDeg = -35.f;
// Time bounds, each INVALID: a step of this peer; the other player's join, world and chat lines.
constexpr uint64_t kStepBoundMs = 30000;
constexpr uint64_t kPeerBoundMs = 300000;

enum class Step {
    Start,
    // host
    HWaitClient, HWaitClientMark, HWaitAsks, HAimOwn, HWaitOwn, HWaitLeaving, HWaitGone,
    // client
    CWaitGo, CAim, CWaitOwnMark, CViewSpot, CViewArrow, CViewBack, CWaitHostPing, CKeys, CLeaveWait, CLeavePing,
    Done
};
enum Role { kNone, kHost, kClient };

std::atomic<int> g_role{kNone};
Step     g_step = Step::Start;
uint64_t g_stepMs = 0;
int      g_ticks = 0;             // this peer's ticks in the step
constexpr float kShotAgeSec = 1.f;
bool     g_hostSeen = false;      // the client's: the host's mark has arrived
float    g_first[3] = {};         // the host's: the client's first mark
int      g_paintedTick = 0;       // the step's tick at which the widget's rect was first read; 0: not yet
const char* g_lastLook = "";      // what the step's last look at the widget lacked
uint32_t g_pointBase = 0, g_rateBase = 0;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::ping_drill);
    return s;
}

const char* RoleName() { return g_role.load(std::memory_order_acquire) == kHost ? "host" : "client"; }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
    g_paintedTick = 0;
    g_lastLook = "not looked at yet";
}

void Within(uint64_t boundMs, const char* what) {
    if (::GetTickCount64() - g_stepMs > boundMs) detail::Finish(RV::Outcome::Invalid, "%s within the bound", what);
}

void Ask() {
    CP::Ask();
    detail::g_lastAskMs = ::GetTickCount64();
}

// The mark of `slot` as this tick's update projected it, or null.
const CP::Mark* Projected(int slot) {
    const CP::Marks& marks = CP::Current();
    for (int i = 0; i < marks.count; ++i)
        if (marks.marks[i].slot == slot) return &marks.marks[i];
    return nullptr;
}

// One look at slot 1's widget for the shape wanted. Unmeasured: there is nothing to judge it by.
enum class Sight { Right, Wrong, Unmeasured };
struct Look {
    Sight       sight;
    const char* what;            // not Right: what stands in the way
    bool        painted = false; // the widget's rect was read
};

// Right for an arrow: the widget shows one. Right for the ripples: they stand with their root centred on the mark's
// projected point. Wrong is said only of a painted widget.
Look LookAt(bool arrowWanted) {
    void* root = nullptr;
    bool arrow = false;
    if (!ui::ping_marks::ShownFor(1, root, arrow)) return {Sight::Unmeasured, "no widget is shown"};
    ue_wrap::FVector2D corner{}, size{};
    const bool painted = U::PixelRect(root, E::GetWorldContext(), corner, size) && size.X > 0.f;
    if (arrowWanted && arrow) return {Sight::Right, "", painted};
    if (!painted) return {Sight::Unmeasured, "the widget has no rect yet"};
    if (arrowWanted) return {Sight::Wrong, "the ripples stand where an arrow belongs", true};
    if (arrow) return {Sight::Wrong, "an arrow stands where the ripples belong", true};
    const CP::Mark* const m = Projected(1);
    if (!m || !m->inFront) return {Sight::Unmeasured, "the mark is not projected in front", true};
    if (std::fabs(corner.X + size.X * 0.5f - m->x) > kPlaceSlackPx || std::fabs(corner.Y + size.Y * 0.5f - m->y) > kPlaceSlackPx)
        return {Sight::Wrong, "the widget stands away from the projected point", true};
    return {Sight::Right, "", true};
}

// One view step: true once the shape stands. FAIL only on a painted widget still wrong kStandTicks after its rect was
// first read in the step (the camera and the widget follow a frame or two late). What could not be measured is INVALID:
// at once when the mark has ended, else at the step's bound.
bool ViewStands(bool arrowWanted, const char* failed) {
    float at[3] = {};
    if (!CP::LiveAt(1, at)) {
        detail::Finish(RV::Outcome::Invalid, "the mark of slot 1 ended before the view was judged: %s", g_lastLook);
        return false;
    }
    const Look look = LookAt(arrowWanted);
    if (look.sight == Sight::Right) return true;
    g_lastLook = look.what;
    if (look.painted && g_paintedTick == 0) g_paintedTick = g_ticks;
    if (look.sight == Sight::Wrong && g_ticks - g_paintedTick >= kStandTicks)
        detail::Finish(RV::Outcome::Fail, "%s: %s", failed, look.what);
    else
        Within(kStepBoundMs, look.what);
    return false;
}

// The three asks the host must refuse: past the wire's bound, no number, and a good point inside 4.5 s of the taken one.
bool SendBadAsks(N::Session& session) {
    float at[3] = {};
    if (!CP::LiveAt(1, at)) return false;
    N::PingAskPayload p{};
    std::memcpy(p.at, at, sizeof(p.at));
    p.at[0] = N::kMaxCoord * 2.f;
    if (!session.SendReliable(N::ReliableKind::PingAsk, &p, sizeof(p))) return false;
    p.at[0] = std::numeric_limits<float>::quiet_NaN();
    if (!session.SendReliable(N::ReliableKind::PingAsk, &p, sizeof(p))) return false;
    std::memcpy(p.at, at, sizeof(p.at));
    return session.SendReliable(N::ReliableKind::PingAsk, &p, sizeof(p));
}

// The end of `slot`'s last mark is the one wanted: true; else the verdict is said.
bool EndedBy(int slot, const char* want) {
    const char* cause = "";
    float age = 0.f;
    if (!CP::LastEnd(slot, cause, age)) {
        detail::Finish(RV::Outcome::Fail, "no mark of slot %d has ended", slot);
        return false;
    }
    UE_LOGI("[PING-DRILL] %s: the mark of slot %d ended: %s at %.2f s", RoleName(), slot, cause, age);
    if (std::strcmp(cause, "expired") == 0) {
        detail::Finish(RV::Outcome::Invalid, "slot %d's mark expired before the session moved", slot);
        return false;
    }
    if (std::strcmp(cause, want) != 0 || age >= CP::kLifeSec) {
        detail::Finish(RV::Outcome::Fail, "slot %d's mark ended with cause '%s' at %.2f s, wanted '%s'", slot, cause, age, want);
        return false;
    }
    return true;
}

void TickHost(N::Session& session) {
    float at[3] = {};
    switch (g_step) {
    case Step::HWaitClient:
        if (session.IsSlotWorldReady(1) && DC::SeenHas(kWatching)) {
            DC::Say(kGo);
            Go(Step::HWaitClientMark);
        } else {
            Within(kPeerBoundMs, "the client was not watching");
        }
        return;
    case Step::HWaitClientMark:
        if (!CP::LiveAt(1, g_first)) {
            Within(kStepBoundMs, "the client's ping did not arrive");
            return;
        }
        g_pointBase = CP::Refused(CP::Refusal::Point);
        g_rateBase = CP::Refused(CP::Refusal::Rate);
        DC::Say(kSentOne);
        Go(Step::HWaitAsks);
        return;
    case Step::HWaitAsks: {
        if (CP::LiveAt(1, at) && std::memcmp(at, g_first, sizeof(at)) != 0) {
            detail::Finish(RV::Outcome::Fail, "an ask the judge must refuse was applied: (%.0f,%.0f,%.0f)", at[0], at[1], at[2]);
            return;
        }
        if (!DC::SeenHas(kAsks)) {
            Within(kStepBoundMs, "the client's asks did not come");
            return;
        }
        const uint32_t point = CP::Refused(CP::Refusal::Point) - g_pointBase, rate = CP::Refused(CP::Refusal::Rate) - g_rateBase;
        if (point != 2 || rate != 1) {
            detail::Finish(RV::Outcome::Fail, "the host refused %u bad points and %u by rate, wanted 2 and 1", point, rate);
            return;
        }
        UE_LOGI("[PING-DRILL] host: refused 2 bad points and 1 by rate, the mark unchanged");
        if (!detail::AimDown(0.f)) {
            detail::Finish(RV::Outcome::Invalid, "the host has no controller to aim");
            return;
        }
        Go(Step::HAimOwn);
        return;
    }
    case Step::HAimOwn:
        if (g_ticks < detail::kAimTicks) return;
        Ask();
        Go(Step::HWaitOwn);
        return;
    case Step::HWaitOwn:
        if (CP::LiveAt(0, at)) {
            DC::Say(kHostPinged);
            Go(Step::HWaitLeaving);
        } else {
            Within(kStepBoundMs, "the host's ping marked nothing");
        }
        return;
    case Step::HWaitLeaving:
        if (DC::SeenHas(kLeaving)) Go(Step::HWaitGone);
        else Within(kPeerBoundMs, "the client's key arms did not finish");
        return;
    case Step::HWaitGone:
        if (session.connectedPeerCount() > 0 || CP::LiveAt(1, at)) {
            Within(kStepBoundMs, "the client did not leave");
            return;
        }
        if (EndedBy(1, "leave"))
            detail::Finish(RV::Outcome::Pass, "a ping both ways with its slot, two bad points and one rate refused, and the "
                                              "leaver's mark ended by his leave");
        return;
    default:
        return;
    }
}

void TickClient(N::Session& session) {
    float at[3] = {};
    if (CP::LiveAt(0, at)) g_hostSeen = true;
    switch (g_step) {
    case Step::CWaitGo:
        if (DC::SeenHas(kGo)) {
            if (!detail::AimDown(0.f)) {
                detail::Finish(RV::Outcome::Invalid, "the client has no controller to aim");
                return;
            }
            Go(Step::CAim);
        } else {
            Within(kPeerBoundMs, "the host's go did not come");
        }
        return;
    case Step::CAim:
        if (g_ticks < detail::kAimTicks) return;
        Ask();
        Go(Step::CWaitOwnMark);
        return;
    case Step::CWaitOwnMark: {
        if (!CP::LiveAt(1, at)) {
            if (DC::SeenHas(kSentOne))
                detail::Finish(RV::Outcome::Fail, "the host said it sent the ping and no mark of slot 1 arrived");
            else
                Within(kStepBoundMs, "the client's ping did not come back");
            return;
        }
        if (!SendBadAsks(session)) {
            detail::Finish(RV::Outcome::Invalid, "the client's asks could not be sent");
            return;
        }
        DC::Say(kAsks);
        void* root = nullptr;
        bool arrow = false;
        if (!ui::ping_marks::ShownFor(1, root, arrow)) {
            detail::Finish(RV::Outcome::Fail, "the mark of slot 1 is live and no widget is shown for it");
            return;
        }
        Go(Step::CViewSpot);
        return;
    }
    case Step::CViewSpot:
        if (ViewStands(false, "the mark is not drawn at its spot")) {
            const CP::Mark* const m = Projected(1);
            if (!m || m->ageSec < kShotAgeSec) return;   // the ripples are wide enough to be seen in a picture by then
            UE_LOGI("[PING-DRILL] client: the mark's widget stands at its projected point");
            const bool shot = harness::screenshot::CaptureNamed(L"ping-client.png");   // the mark beside the game's own HUD
            UE_LOGW("rig: SHOT-READY ping-client -> coop-screenshots/ping-client.png saved=%d", shot ? 1 : 0);
            detail::AimDown(180.f);
            Go(Step::CViewArrow);
        }
        return;
    case Step::CViewArrow:
        if (ViewStands(true, "no arrow with the mark behind the camera")) {
            if (g_ticks < detail::kAimTicks) return;   // the picture shows the frame before this one, the turn's own
            UE_LOGI("[PING-DRILL] client: looking away, an arrow");
            const bool shot = harness::screenshot::CaptureNamed(L"ping-client-arrow.png");
            UE_LOGW("rig: SHOT-READY ping-client-arrow -> coop-screenshots/ping-client-arrow.png saved=%d", shot ? 1 : 0);
            detail::AimDown(0.f);
            Go(Step::CViewBack);
        }
        return;
    case Step::CViewBack:
        if (ViewStands(false, "the ripples did not come back")) {
            UE_LOGI("[PING-DRILL] client: looking back, the ripples again");
            Go(Step::CWaitHostPing);
        }
        return;
    case Step::CWaitHostPing:
        if (!DC::SeenHas(kHostPinged)) {
            Within(kStepBoundMs, "the host's ping line did not come");
        } else if (!g_hostSeen) {
            detail::Finish(RV::Outcome::Fail, "the host said it pinged and no mark of slot 0 arrived");
        } else {
            Go(Step::CKeys);
        }
        return;
    case Step::CKeys:
        if (key::Tick()) {
            DC::Say(kLeaving);
            Go(Step::CLeaveWait);
        }
        return;
    case Step::CLeaveWait:
        // The line must be the host's before the session goes, and the last ping's cooldown over.
        if (!DC::SeenHas(kLeaving) || ::GetTickCount64() - detail::g_lastAskMs < detail::kBetweenPingsMs) {
            Within(kStepBoundMs, "the leaving line did not come back");
        } else {
            detail::AimDown(0.f);
            Go(Step::CLeavePing);
        }
        return;
    case Step::CLeavePing:
        if (g_ticks == detail::kAimTicks) Ask();
        if (g_ticks <= detail::kAimTicks || !CP::LiveAt(1, at)) {
            Within(kStepBoundMs, "the leaver's ping did not come back");
            return;
        }
        coop::net_pump::FleeToMainMenuOnDeath(session, "ping drill: the leaver");
        if (EndedBy(1, "session")) {
            UE_LOGI("[PING-DRILL] client: steps done, all held");
            key::Restore();
            Go(Step::Done);
        }
        return;
    default:
        return;
    }
}

}  // namespace

namespace detail {

uint64_t g_lastAskMs = 0;

void Finish(RV::Outcome o, const char* fmt, ...) {
    key::Restore();
    char what[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    Go(Step::Done);
}

bool AimDown(float yawOffset) {
    static float s_yaw = 0.f;
    static bool s_read = false;
    void* const controller = ue_wrap::world_identity::LocalController();
    if (!controller) return false;
    if (!s_read) {
        s_yaw = E::GetCameraRotation().Yaw;
        s_read = true;
    }
    ue_wrap::FRotator rot{};
    rot.Pitch = kLookDownDeg;
    rot.Yaw = s_yaw + yawOffset;
    E::SetControlRotation(controller, rot);
    return true;
}

}  // namespace detail

void Tick(N::Session* session) {
    if (!Armed() || g_step == Step::Done) return;
    const int role = g_role.load(std::memory_order_acquire);
    if (role == kNone || !session || !coop::players::Registry::Get().Local()) return;
    ++g_ticks;
    if (g_step == Step::Start) {
        // The chat is recorded from the first read on, so no line of the other peer is missed.
        if (role == kHost) {
            DC::SeenHas(kWatching);
            Go(Step::HWaitClient);
        } else if (session->connected()) {
            DC::SeenHas(kGo);
            DC::Say(kWatching);
            Go(Step::CWaitGo);
        }
        return;
    }
    if (role == kHost) TickHost(*session);
    else TickClient(*session);
}

void OnMilestone(const char* milestone) {
    if (!Armed()) return;
    if (std::strcmp(milestone, "hosting") == 0) g_role.store(kHost, std::memory_order_release);
    else if (std::strcmp(milestone, "joined") == 0) g_role.store(kClient, std::memory_order_release);
}

}  // namespace coop::dev::ping_drill
