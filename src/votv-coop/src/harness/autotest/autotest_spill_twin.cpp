// harness/autotest/autotest_spill_twin.cpp -- TEST-ONLY: the spill drill's twin_clean arm (config spill_drill=twin_clean), a
// measure arm of the decals the grime lane keys by a 2 cm place and the spill lane by class and spot.
//
// It stages the falling body's twin marks as step G does (autotest_spill_world.cpp) and cleans them with the game's own verb:
// the host holds a sponge, turns its view until the player's own trace lands on the place, and clicks the sponge's own
// playerHandUse_LMB (the sponge wet, as a dip leaves it) until no mark stands there. Every area clean the game makes, the
// sponge's 15 cm sphere included, lowers the decals of one place together.
//
// Before it cleans, the host asks each lane whether it holds the decal (the grime lane's key, the spill lane's record row):
// those lanes, and only those, will send its ends, and the host waits for their sends and tells the client how many. The ends
// are counted by class and place (decal_end_tally), so no other decal's end is read. The client's count at the spot must be the
// host's, decided when it is or when each end the host sent has been applied; the line `spill-drill: twin_clean host=<n>
// client=<m> grime_ends=<g> spill_ends=<s>` records it either way. Every wait ends on an event; a bound says INVALID.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aim_fan.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_sync.h"
#include "coop/player/hand_item.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spill_replay.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace B = ue_wrap::bucket;
namespace G = ue_wrap::grime;
namespace HB = coop::hand_item;
namespace HR = ue_wrap::hit_result;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace T = coop::decal_end_tally;
using PS::AwaitText;
using PS::Mark;

constexpr float kSpotCm = 0.05f;   // a copy lies at the host's own floats; the rows carry them to the thousandth
constexpr int kEndBoundS = 30;     // a lane that holds the decal sends and applies its end within a tick or two: a bound says INVALID
constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr float kAimCm = 10.f;      // the player's trace lands this near the place: the sponge cleans a 15 cm sphere round it
constexpr int kAimBoundS = 100;     // the fan's 121 poses, six polls each, end first: the bound only backs it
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

// The row with the most marks at its place, null when none; `twins` is that count.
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

// The live decals of `r`'s class at its place. Game thread.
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

// The ends `lane` noted of the decal at `r`.
uint32_t EndsOf(T::Lane lane, const Row& r) { return T::CountAt(lane, r.cls, r.at, kSpotCm); }

void Abort(const std::string& why) {
    Mark("tc_arm", "ABORT");
    Mark("tc_cleaned", "ABORT");
    RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: %s", why.c_str());
}

// ---- the host's sponge ------------------------------------------------------------------------------------------------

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

// A sponge in the host's hand, as a pickup puts it (HoldSponge), and the view turned until the player's own trace lands within
// kAimCm of `spot`: the fan of coop/dev/director/aim_fan, read against the player's raw hitResult. False with the reason.
bool StageSponge(const Row& spot, std::string& why) {
    if (!HoldSponge()) {
        why = "the host could not spawn and hold a sponge";
        return false;
    }
    if (!WaitFor([&] {
            void* const hand = HB::LocalHandActor();
            return hand && R::ClassNameOf(hand) == kSpongeCls;
        }, kHandBoundS)) {
        why = "the sponge never stood in the host's hand";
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

// One left click of the held sponge, its own verb, the sponge wet first: a sponge strokes only while `power` is above zero, which
// a dip in water or a bucket sets and each stroke wears down.
bool Click() {
    bool ran = false;
    OnGameThread([&] {
        void* const hand = HB::LocalHandActor();
        void* const me = Me();
        static R::InstanceOffset sPower{L"power"};
        const int32_t off = hand && R::ClassNameOf(hand) == kSpongeCls ? sPower.Of(hand) : -1;
        if (!me || off < 0) return;
        const float wet = 1.f;
        std::memcpy(static_cast<char*>(hand) + off, &wet, sizeof(wet));
        ran = B::CallHandUseLmb(hand, me);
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

// Clicks, each waited out until its stroke moves a mark at `spot`, until `done` (a game-thread predicate) holds. False with the
// reason when the verb does not run, a run of clicks moves nothing, or the bound is spent.
bool StrokeUntil(const Row& spot, const std::function<bool()>& done, std::string& why) {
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
        const bool moved = WaitFor([&] { return Moved(before, SigAt(spot)); }, kStrokeBoundS);
        Release();
        dead = moved ? 0 : dead + 1;
        if (dead >= kDeadClicks) {
            OnGameThread([&] { why = std::to_string(kDeadClicks) + " clicks of the sponge moved no mark: " + TraceText(spot); });
            return false;
        }
    }
    why = "the sponge's clicks did not finish within " + std::to_string(kMaxClicks);
    return false;
}

}  // namespace

bool TwinCleanArm() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) == "twin_clean";
}

void TwinCleanHost() {
    if (!PS::Await("client_ready", 480)) return;
    if (!TwinStageHost()) return;
    const auto rows = ParseRows(HostMarkRows());
    size_t twins = 0;
    const Row* spot = PickSpot(rows, twins);
    if (!spot || twins < 2) {
        Abort("the host's falling body left no place with two identical marks");
        return;
    }
    UE_LOGI("spill-drill: twin_clean: %zu identical marks of %ls at (%.3f %.3f %.3f)", twins, spot->cls.c_str(), spot->at.X,
            spot->at.Y, spot->at.Z);
    char place[160];
    std::snprintf(place, sizeof(place), "%ls %.3f %.3f %.3f", spot->cls.c_str(), spot->at.X, spot->at.Y, spot->at.Z);
    Mark("tc_arm", place);
    std::string armed;
    if (!AwaitText("tc_armed", armed, 60) || armed == "ABORT") return;
    std::string why;
    if (!StageSponge(*spot, why)) {
        Abort(why);
        return;
    }
    // The lanes that will send the marks' ends are the ones that hold them now; a lane the red arm switched off sends none.
    bool grimeLane = false, spillLane = false;
    size_t held = 0;
    OnGameThread([&] {
        T::Clear();
        const auto here = AtSpot(*spot);
        held = here.size();
        if (here.empty()) return;
        grimeLane = coop::grime_sync::HasKey(here.front()) &&
                    !coop::config::ResolveFlag(::coop::config_registry::rows::grime_end_send_off);
        spillLane = coop::spill_sync::SaysEndOf(here.front());
    });
    if (held != twins) {
        Abort(held == 0 ? "the host holds no mark at the place it staged"
                        : "the host holds a different number of marks at the place than it made");
        return;
    }
    if (!grimeLane && !spillLane) {
        Abort("no lane of the host holds the marks, so none sends their ends");
        return;
    }
    // The game's own clean ends the marks: the sponge's strokes until none stands at the place.
    if (!StrokeUntil(*spot, [&] { return AtSpot(*spot).empty(); }, why)) {
        Abort(why);
        return;
    }
    UE_LOGI("spill-drill: twin_clean: the sponge cleaned %zu marks away; held by the grime lane %d, by the spill lane %d", twins,
            grimeLane ? 1 : 0, spillLane ? 1 : 0);
    // Each lane that holds the marks sends an end for each: the lane's own note, at this class and place.
    const bool sent = WaitFor([&] {
        return (!grimeLane || EndsOf(T::Lane::GrimeSent, *spot) >= twins) && (!spillLane || EndsOf(T::Lane::SpillSent, *spot) >= twins);
    }, kEndBoundS);
    if (!sent) {
        Abort(std::string("the host's ") + (grimeLane && EndsOf(T::Lane::GrimeSent, *spot) < twins ? "grime" : "spill") +
              " lane holds the cleaned marks and did not send an end of each");
        return;
    }
    size_t n = 0;
    uint32_t gSent = 0, sSent = 0;
    OnGameThread([&] {
        n = AtSpot(*spot).size();
        gSent = EndsOf(T::Lane::GrimeSent, *spot);
        sSent = EndsOf(T::Lane::SpillSent, *spot);
    });
    Mark("tc_cleaned", std::to_string(n) + " " + std::to_string(gSent) + " " + std::to_string(sSent));
    std::string result;
    if (!AwaitText("tc_result", result, 90)) return;
    unsigned m = 0, g = 0, s = 0;
    std::string late;
    if (!(std::istringstream(result) >> m >> g >> s >> late)) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the client's result is unreadable: %s", result.c_str());
        return;
    }
    UE_LOGI("spill-drill: twin_clean host=%zu client=%u grime_ends=%u spill_ends=%u", n, m, g, s);
    if (late[0] != '-') {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the client's %s ends did not all arrive (host=%zu client=%u)", late.c_str(), n, m);
        return;
    }
    if (m != n) {
        UE_LOGW("spill-drill: VERDICT FAIL twin_clean host=%zu client=%u", n, m);
        RV::Say("spill-drill", RV::Outcome::Fail, "twin_clean host=%zu client=%u grime_ends=%u spill_ends=%u", n, m, g, s);
    } else {
        UE_LOGI("spill-drill: VERDICT PASS");
        RV::Say("spill-drill", RV::Outcome::Pass, "twin_clean host=%zu client=%u grime_ends=%u spill_ends=%u", n, m, g, s);
    }
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void TwinCleanClient() {
    if (!HostPuppetUp()) return;
    if (!meet::WalkToHost("spill-drill")) return;
    Mark("client_ready");
    if (!TwinStageClient()) return;
    std::string arm;
    if (!AwaitText("tc_arm", arm, 240) || arm == "ABORT") return;
    const auto rows = ParseRows(arm);
    if (rows.empty()) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the place of the twin marks could not be read");
        return;
    }
    const Row& spot = rows.front();
    T::Clear();
    Mark("tc_armed");
    std::string sent;
    if (!AwaitText("tc_cleaned", sent, 240) || sent == "ABORT") return;
    unsigned n = 0, grimeSent = 0, spillSent = 0;
    if (!(std::istringstream(sent) >> n >> grimeSent >> spillSent)) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the host's ends are unreadable: %s", sent.c_str());
        return;
    }
    // The marks are as gone here as on the host, or each end the host sent has been applied here: the last applied end.
    const bool decided = WaitFor([&] {
        return AtSpot(spot).size() == n ||
               ((grimeSent == 0 || EndsOf(T::Lane::GrimeApplied, spot) >= grimeSent) &&
                (spillSent == 0 || EndsOf(T::Lane::SpillApplied, spot) >= spillSent));
    }, kEndBoundS);
    size_t m = 0;
    OnGameThread([&] { m = AtSpot(spot).size(); });
    const uint32_t grime = EndsOf(T::Lane::GrimeApplied, spot), spill = EndsOf(T::Lane::SpillApplied, spot);
    UE_LOGI("spill-drill: twin_clean client=%zu grime_ends=%u spill_ends=%u", m, grime, spill);
    Mark("tc_result", std::to_string(m) + " " + std::to_string(grime) + " " + std::to_string(spill) + (decided ? " -" : " bound"));
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace harness::autotest::spill_drill
