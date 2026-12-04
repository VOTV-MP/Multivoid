// harness/autotest/autotest_spill_twin.cpp -- TEST-ONLY: the spill drill's twin arms (config spill_drill=twin_clean and
// twin_layer), measure arms of the decals the grime lane keys by a 2 cm place and the spill lane by class and spot.
//
// Both stage the falling body's twin marks as step G does (autotest_spill_world.cpp) and clean them with the game's own verb:
// the host walks with the director to a stand beside the place, holds a sponge, turns its view until the player's own trace
// lands on the place, and clicks the sponge's own
// playerHandUse_LMB (the sponge wet, as a dip leaves it) until the work is done. Every area clean the game makes, the sponge's
// 15 cm sphere included, lowers the decals of one place together. Every wait ends on an event; a bound says INVALID.
//
// twin_clean: the host cleans the marks away. Before it cleans, the host asks each lane whether it holds the decal (the grime
// lane's key, the spill lane's record row): those lanes, and only those, will send its ends, and the host waits for their
// sends and tells the client how many. The ends are counted by class and place (decal_end_tally), so no other decal's end is
// read. The client's count at the spot must be the host's; the line `spill-drill: twin_clean host=<n> client=<m>
// grime_ends=<g> spill_ends=<s>` records it either way.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/interactables/grime_sync.h"
#include "coop/player/hand_item.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spill_replay.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/actors/bucket.h"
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
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

// twin_layer: a mark laid later on an older one, the case a save cannot show. The host sponges the first body's marks down to
// about 40, a second body lays marks at the same place (100), and the sponge clicks until the older ones end while the newer
// live. Both peers then read the count and the values at the place once their lane has completed index passes after the
// stroke; the line `spill-drill: twin_layer host=<n> (<values>) client=<m> (<values>)` records them either way. FAIL when the
// host lost a mark the game's clean kept, or the client differs from the host.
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
constexpr float kStandCm = 100.f;   // the director's walk ends this near the place, flat: inside the player's reach
constexpr int kWalkBoundS = 60;     // the director's own deadline for a walk of a few metres
constexpr int kAimBoundS = 10;      // the player stands in reach, so the nearest poses of the fan name the place
constexpr int kHandBoundS = 10;     // the sponge stands in the hand within a tick or two of the pickup
constexpr int kStrokeBoundS = 3;    // a click's stroke lands 0.25 s after it
constexpr int kDeadClicks = 6;      // clicks in a row that moved no mark end the arm INVALID
constexpr int kMaxClicks = 400;
constexpr float kMovedProcess = 0.001f;
constexpr float kPartway = 40.f;    // twin_layer: the first marks are sponged down to this dirt, or the click that crosses it
constexpr float kSameProcess = 1.0f;   // twin_layer: two values this near are one, and a value this far under the game's is the lane's
constexpr uint32_t kSettlePasses = 2;  // twin_layer: index passes of the peer's grime lane after the stroke, which end what the lane ends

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

// The dirt of each live decal at `r`'s place, the dirtiest first. Game thread.
std::vector<float> ValuesAt(const Row& r) {
    std::vector<float> v;
    for (void* d : AtSpot(r)) {
        float p = 0.f;
        if (G::ReadProcess(d, p)) v.push_back(p);
    }
    std::sort(v.begin(), v.end(), std::greater<float>());
    return v;
}

// The values as the drill's lines and signals write them: `100.0 100.0 40.0` (a signal is read back by whitespace).
std::string Text(const std::vector<float>& v, const char* sep = " ") {
    std::string out;
    char num[32];
    for (const float f : v) {
        std::snprintf(num, sizeof(num), "%.1f", static_cast<double>(f));
        out += (out.empty() ? "" : sep) + std::string(num);
    }
    return out;
}

bool SameValues(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::fabs(a[i] - b[i]) > kSameProcess) return false;
    return true;
}

// The ends `lane` noted of the decal at `r`.
uint32_t EndsOf(T::Lane lane, const Row& r) { return T::CountAt(lane, r.cls, r.at, kSpotCm); }

void Abort(const std::string& why) {
    Mark("tc_arm", "ABORT");
    Mark("tc_cleaned", "ABORT");
    RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: %s", why.c_str());
}

// The signals the peer waits on, ABORT, and the verdict said once.
void AbortLayer(std::initializer_list<const char*> names, const std::string& why) {
    for (const char* n : names) Mark(n, "ABORT");
    RV::Say("spill-drill", RV::Outcome::Invalid, "twin_layer: %s", why.c_str());
}

// The verdict FAIL, decided where the mismatch appeared: said once, the peer's waits ended.
void FailLayer(std::initializer_list<const char*> names, const std::string& what) {
    for (const char* n : names) Mark(n, "ABORT");
    UE_LOGW("spill-drill: VERDICT FAIL twin_layer: %s", what.c_str());
    RV::Say("spill-drill", RV::Outcome::Fail, "twin_layer: %s", what.c_str());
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

// The host walked by the director (never a teleport) to within kStandCm of `spot`, flat, over the NavMesh. The walk comes first:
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

// The host walked to a stand beside `spot` (WalkToStand), a sponge in its hand as a pickup puts it (HoldSponge), and the view
// turned until the player's own trace lands within kAimCm of `spot`: the fan of coop/dev/director/aim_fan, started once the
// walk has arrived, read against the player's raw hitResult. False with the reason.
bool StageSponge(const Row& spot, std::string& why) {
    if (!WalkToStand(spot, why)) return false;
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

// Clicks, each waited out until its stroke moves a mark at `spot`, until `done` (a game-thread predicate) holds. The sponge is
// wet once before the series, and again after a click whose stroke moved nothing (its power ran out). `onStroke`, when given,
// runs on the game thread at each stroke's applied event, before `done` is asked. False with the reason when a verb does not
// run, a run of clicks moves nothing, or the bound is spent.
bool StrokeUntil(const Row& spot, const std::function<bool()>& done, std::string& why,
                 const std::function<void()>& onStroke = nullptr) {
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

// How many of the grime lane's index passes this peer has completed.
uint32_t Passes() { return coop::grime_sync::Tallies().passes; }

bool Settled(uint32_t from) { return Passes() >= from + kSettlePasses; }

// twin_layer's model of the game's area clean: a stroke takes the same amount off every decal in its sphere, so a decal laid at
// `laid` and stroked n times holds laid - n * amount, and ends once that is spent. The amount is the first stroke's own drop,
// the smallest of any held decal's. The grime lane lowering a decal to its key's floor, or ending it early, reads as a value
// below the model's, said at the stroke event where it first shows. Game thread.
class LayerModel {
public:
    explicit LayerModel(const Row& spot) : spot_(spot) {}

    // The decals at the place that the model does not hold are laid now: the first batch at what it reads, every later one at
    // the first batch's highest value, which a lowered one is a fault against already.
    void Observe() {
        const bool first = held_.empty();
        for (void* d : AtSpot(spot_)) {
            if (Holds(d)) continue;
            float p = 0.f;
            if (!G::ReadProcess(d, p)) continue;
            Tracked t;
            t.ref.Set(d);
            t.expected = first ? p : laid_;
            t.last = p;
            if (first && p > laid_) laid_ = p;
            held_.push_back(t);
            if (!first && p < laid_ - kSameProcess) Fault(held_.size() - 1, "lowered as it was laid", p);
        }
        lastPasses_ = Passes();
    }

    // A stroke has landed: every held decal is expected one amount lower, then judged. Logs the values at the place.
    void Stroke() {
        ++strokes_;
        if (amount_ < 0.f) {
            for (const Tracked& t : held_) {
                float p = 0.f;
                void* const d = t.gone ? nullptr : t.ref.Get();
                if (d && G::ReadProcess(d, p) && t.last - p > kMovedProcess && (amount_ < 0.f || t.last - p < amount_)) amount_ = t.last - p;
            }
            if (amount_ < 0.f) fail_ = "the first stroke lowered no held decal's value, so the game's amount is unread";
        }
        if (amount_ > 0.f)
            for (Tracked& t : held_)
                if (!t.gone) t.expected -= amount_;
        Judge("at the stroke");
        UE_LOGI("spill-drill: twin_layer: stroke %d host values %s", strokes_, Text(ValuesAt(spot_), ",").c_str());
        lastPasses_ = Passes();
    }

    // The same judgement with no stroke between: after the lane's index passes.
    void Check() { Judge("after the lane's passes"); }

    bool Failed() const { return !fail_.empty(); }
    const std::string& Fail() const { return fail_; }

private:
    struct Tracked {
        ue_wrap::CachedObjRef ref;
        float expected = 0.f;   // what the game's strokes leave it at
        float last = 0.f;       // what it read at the previous event
        bool gone = false;
    };

    bool Holds(void* d) const {
        for (const Tracked& t : held_)
            if (t.ref.Raw() == d) return true;
        return false;
    }

    void Judge(const char* when) {
        for (size_t i = 0; i < held_.size() && fail_.empty(); ++i) {
            Tracked& t = held_[i];
            if (t.gone) continue;
            float p = 0.f;
            void* const d = t.ref.Get();
            if (d && G::ReadProcess(d, p)) {
                t.last = p;
                if (p < t.expected - kSameProcess) Fault(i, when, p);
            } else {
                t.gone = true;
                if (t.expected > kSameProcess) Fault(i, when, -1.f);
            }
        }
    }

    // The first fault is the verdict's text: the decal, what the game's strokes leave it at, what it holds (or that it ended).
    void Fault(size_t i, const char* when, float actual) {
        if (!fail_.empty()) return;
        char text[420];
        std::snprintf(text, sizeof(text),
                      "decal #%zu (%ls) %s: expected %.1f after %d stroke(s) of %.1f, %s; %u index pass(es) since the previous stroke -- "
                      "the host log's `grime: applied process=<v> (was <w>, floor at index)` line (grime_log) names the key lowered",
                      i + 1, spot_.cls.c_str(), when, static_cast<double>(held_[i].expected), strokes_, static_cast<double>(amount_),
                      actual < 0.f ? "it has ended" : ("it holds " + Text({actual})).c_str(), Passes() - lastPasses_);
        fail_ = text;
    }

    const Row& spot_;
    std::vector<Tracked> held_;
    float laid_ = 0.f;
    float amount_ = -1.f;
    int strokes_ = 0;
    uint32_t lastPasses_ = 0;
    std::string fail_;
};

}  // namespace

bool TwinCleanArm() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) == "twin_clean";
}

bool TwinLayerArm() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) == "twin_layer";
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
        grimeLane = coop::grime_decal_host::EidOf(here.front()) != coop::element::kInvalidId &&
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

void TwinLayerHost() {
    if (!PS::Await("client_ready", 480)) return;
    ue_wrap::FVector origin{};   // where the host stands for the first body: the second begins over the same place after the walk
    bool read = false;
    OnGameThread([&] { read = Me() && E::TryGetActorLocation(Me(), origin); });
    if (!read) {
        AbortLayer({"tl_arm", "tl_partway", "tl_second", "tl_struck"}, "the host's own place is unread");
        return;
    }
    if (!TwinStageHost()) return;
    const auto rows = ParseRows(HostMarkRows());
    size_t twins = 0;
    const Row* spot = PickSpot(rows, twins);
    if (!spot) {
        AbortLayer({"tl_arm", "tl_partway", "tl_second", "tl_struck"}, "the host's falling body left no mark");
        return;
    }
    UE_LOGI("spill-drill: twin_layer: %zu mark(s) of %ls at (%.3f %.3f %.3f)", twins, spot->cls.c_str(), spot->at.X, spot->at.Y,
            spot->at.Z);
    char place[160];
    std::snprintf(place, sizeof(place), "%ls %.3f %.3f %.3f", spot->cls.c_str(), spot->at.X, spot->at.Y, spot->at.Z);
    Mark("tl_arm", place);
    std::string armed;
    if (!AwaitText("tl_armed", armed, 60) || armed == "ABORT") return;
    std::string why;
    if (!StageSponge(*spot, why)) {
        AbortLayer({"tl_partway", "tl_second", "tl_struck"}, why);
        return;
    }
    // The first marks, sponged from 100 down to about 40, each stroke judged against the game's own amount.
    LayerModel model(*spot);
    OnGameThread([&] { model.Observe(); });
    if (!StrokeUntil(*spot, [&] {
            const auto v = ValuesAt(*spot);
            return model.Failed() || v.empty() || v.front() <= kPartway;
        }, why, [&] { model.Stroke(); })) {
        AbortLayer({"tl_partway", "tl_second", "tl_struck"}, why);
        return;
    }
    if (model.Failed()) {
        FailLayer({"tl_partway", "tl_second", "tl_struck"}, model.Fail());
        return;
    }
    std::vector<float> older;
    OnGameThread([&] { older = ValuesAt(*spot); });
    if (older.empty()) {
        AbortLayer({"tl_partway", "tl_second", "tl_struck"}, "the sponge ended the first marks before it took them to " + Text({kPartway}));
        return;
    }
    UE_LOGI("spill-drill: twin_layer: the first %zu mark(s) are at %s", older.size(), Text(older).c_str());
    Mark("tl_partway", Text({older.front()}));
    std::string seen;
    if (!AwaitText("tl_partway_seen", seen, 120) || seen == "ABORT") return;
    // The second marks, laid by a second falling body begun where the first began.
    std::vector<void*> second;
    if (!TwinLayerBody(origin, second)) {   // the verdict is said by the body's own step; the client's waits end
        for (const char* name : {"tl_second", "tl_struck"}) Mark(name, "ABORT");
        return;
    }
    size_t before = 0;
    std::vector<float> both;
    OnGameThread([&] {
        before = AtSpot(*spot).size();
        both = ValuesAt(*spot);
    });
    if (before <= older.size()) {
        AbortLayer({"tl_second", "tl_struck"}, "the second falling body left no mark at the first marks' place (" + std::to_string(before) +
                                                    " stand there, " + std::to_string(older.size()) + " were there)");
        return;
    }
    UE_LOGI("spill-drill: twin_layer: %zu mark(s) at the place now: %s", before, Text(both).c_str());
    OnGameThread([&] { model.Observe(); });
    if (model.Failed()) {
        FailLayer({"tl_second", "tl_struck"}, model.Fail());
        return;
    }
    Mark("tl_second", std::to_string(second.size()));
    if (!AwaitText("tl_second_seen", seen, 120) || seen == "ABORT") return;
    // Clicks until the older marks end while the newer stand: the count the game's clean leaves is read as it leaves it, and the
    // host's lane then gets its index passes to end what it ends.
    size_t gameLeft = 0;
    uint32_t from = 0;
    OnGameThread([&] { T::Clear(); });
    if (!StrokeUntil(*spot, [&] {
            if (model.Failed()) return true;
            const size_t n = AtSpot(*spot).size();
            if (n >= before) return false;
            gameLeft = n;
            from = Passes();
            return true;
        }, why, [&] { model.Stroke(); })) {
        AbortLayer({"tl_struck"}, why);
        return;
    }
    if (model.Failed()) {
        FailLayer({"tl_struck"}, model.Fail());
        return;
    }
    if (!WaitFor([&] { return Settled(from); }, kEndBoundS)) {
        AbortLayer({"tl_struck"}, "the host's grime lane completed no index pass after the stroke");
        return;
    }
    OnGameThread([&] { model.Check(); });
    if (model.Failed()) {
        FailLayer({"tl_struck"}, model.Fail());
        return;
    }
    size_t n = 0;
    std::vector<float> values;
    uint32_t laneEnds = 0;
    OnGameThread([&] {
        n = AtSpot(*spot).size();
        values = ValuesAt(*spot);
        laneEnds = EndsOf(T::Lane::GrimeApplied, *spot) + EndsOf(T::Lane::SpillApplied, *spot);
    });
    UE_LOGI("spill-drill: twin_layer: the game's clean left %zu of %zu; after the lane's passes the host holds %zu, and its lanes ended %u",
            gameLeft, before, n, laneEnds);
    Mark("tl_struck", std::to_string(gameLeft));
    std::string result;
    if (!AwaitText("tl_result", result, 120) || result == "ABORT") return;
    std::istringstream in(result);
    size_t m = 0;
    in >> m;
    std::vector<float> clientValues;
    for (float f = 0.f; in >> f;) clientValues.push_back(f);
    UE_LOGI("spill-drill: twin_layer host=%zu (%s) client=%zu (%s)", n, Text(values).c_str(), m, Text(clientValues).c_str());
    const bool hostLost = n < gameLeft || laneEnds > 0;
    const bool differs = m != n || !SameValues(values, clientValues);
    if (hostLost || differs) {
        UE_LOGW("spill-drill: VERDICT FAIL twin_layer host=%zu client=%zu", n, m);
        RV::Say("spill-drill", RV::Outcome::Fail, "twin_layer host=%zu (%s) client=%zu (%s): %s", n, Text(values).c_str(), m,
                Text(clientValues).c_str(),
                hostLost ? "the host's lane ended a mark the game's clean kept" : "the client's marks differ from the host's");
    } else {
        UE_LOGI("spill-drill: VERDICT PASS");
        RV::Say("spill-drill", RV::Outcome::Pass, "twin_layer host=%zu (%s) client=%zu (%s)", n, Text(values).c_str(), m,
                Text(clientValues).c_str());
    }
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void TwinLayerClient() {
    if (!HostPuppetUp()) return;
    if (!meet::WalkToHost("spill-drill")) return;
    Mark("client_ready");
    if (!TwinStageClient()) return;
    std::string arm;
    if (!AwaitText("tl_arm", arm, 240) || arm == "ABORT") return;
    const auto rows = ParseRows(arm);
    if (rows.empty()) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_layer: the place of the first marks could not be read");
        return;
    }
    const Row& spot = rows.front();
    OnGameThread([&] { T::Clear(); });
    Mark("tl_armed");
    // The host's sponged marks are as dirty here as there, so the second marks meet a lane that holds the lowered value.
    std::string partway;
    if (!AwaitText("tl_partway", partway, 240) || partway == "ABORT") return;
    const float hostPart = std::stof(partway);
    if (!WaitFor([&] {
            const auto v = ValuesAt(spot);
            return !v.empty() && v.front() <= hostPart + kSameProcess;
        }, kEndBoundS)) {
        AbortLayer({"tl_partway_seen", "tl_second_seen", "tl_result"}, "the host's sponged value " + partway + " never reached this copy");
        return;
    }
    coop::spill_sync::BloodTally s0{};
    OnGameThread([&] { s0 = coop::spill_sync::Blood(); });
    Mark("tl_partway_seen");
    // The lane has met each of the host's second marks: made here, or refused (a class this process has not loaded).
    std::string count;
    if (!AwaitText("tl_second", count, 240) || count == "ABORT") return;
    const uint32_t second = static_cast<uint32_t>(std::stoul(count));
    if (!WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return (t.made - s0.made) + (t.refused - s0.refused) >= second;
        }, 60)) {
        AbortLayer({"tl_second_seen", "tl_result"}, "this client's lane never met the host's second marks");
        return;
    }
    Mark("tl_second_seen");
    std::string struck;
    if (!AwaitText("tl_struck", struck, 240) || struck == "ABORT") return;
    uint32_t from = 0;
    OnGameThread([&] { from = Passes(); });
    if (!WaitFor([&] { return Settled(from); }, kEndBoundS)) {
        AbortLayer({"tl_result"}, "this client's grime lane completed no index pass after the host's stroke");
        return;
    }
    std::vector<float> values;
    size_t m = 0;
    OnGameThread([&] {
        m = AtSpot(spot).size();
        values = ValuesAt(spot);
    });
    UE_LOGI("spill-drill: twin_layer client=%zu (%s)", m, Text(values).c_str());
    Mark("tl_result", std::to_string(m) + " " + Text(values));
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace harness::autotest::spill_drill
