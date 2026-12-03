// harness/autotest/autotest_spill_twin.cpp -- TEST-ONLY: the spill drill's twin_clean arm (config spill_drill=twin_clean), a
// measure arm: when the host cleans ONE of three identical twin marks, may two lanes each end one copy on a live client?
// The grime lane keys a decal by a 2 cm place and the spill lane by class and spot, and both may send the end. The arm stages
// the falling body's twin marks as step G does (autotest_spill_world.cpp), then the host cleans one of them through the decal's
// own clean (past its dirt, the call the rain makes). Before it cleans, the host asks each lane whether it holds the decal (the
// grime lane's key, the spill lane's record row): those lanes, and only those, will send its end, and the host waits for their
// sends and tells the client which to expect. The ends are counted by class and place (decal_end_tally), so no other decal's end
// is read. The client's count at the spot must be the host's; the line `spill-drill: twin_clean host=<n> client=<m>
// grime_ends=<g> spill_ends=<s>` records it either way. Every wait ends on an event; a bound says INVALID, naming the lane.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_sync.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spill_replay.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace T = coop::decal_end_tally;
using PS::AwaitText;
using PS::Mark;

constexpr float kSpotCm = 0.05f;   // a copy lies at the host's own floats; the rows carry them to the thousandth
constexpr int kEndBoundS = 30;     // a lane that holds the decal sends and applies its end within a tick or two: a bound says INVALID

// The host's marks at `r`'s place, `r` among them.
size_t Twins(const std::vector<Row>& rows, const Row& r) {
    size_t n = 0;
    for (const Row& o : rows) {
        const float dx = o.at.X - r.at.X, dy = o.at.Y - r.at.Y, dz = o.at.Z - r.at.Z;
        if (o.cls == r.cls && dx * dx + dy * dy + dz * dz <= kSpotCm * kSpotCm) ++n;
    }
    return n;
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

}  // namespace

bool TwinCleanArm() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) == "twin_clean";
}

void TwinCleanHost() {
    if (!PS::Await("client_ready", 480)) return;
    if (!TwinStageHost()) return;
    const auto rows = ParseRows(HostMarkRows());
    const Row* spot = nullptr;
    size_t twins = 0;
    for (const Row& r : rows)
        if (Twins(rows, r) > twins) {
            twins = Twins(rows, r);
            spot = &r;
        }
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
    // The host cleans one of the marks: the decal's own clean, taken past its dirt. The lanes that will send its end are the
    // ones that hold it now.
    bool grimeLane = false, spillLane = false, cleaned = false;
    size_t held = 0;
    OnGameThread([&] {
        T::Clear();
        const auto here = AtSpot(*spot);
        held = here.size();
        if (here.empty()) return;
        grimeLane = coop::grime_sync::HasKey(here.front());
        spillLane = coop::spill_sync::SaysEndOf(here.front());
        cleaned = Clean(here.front(), 100000.f, nullptr);
    });
    if (held == 0 || !cleaned || held != twins) {
        Abort(held == 0 ? "the host holds no mark at the place it staged" : !cleaned ? "the host's clean of one mark failed"
                                                                      : "the host holds a different number of marks at the place than it made");
        return;
    }
    UE_LOGI("spill-drill: twin_clean: the host cleaned one of %zu marks; held by the grime lane %d, by the spill lane %d", twins,
            grimeLane ? 1 : 0, spillLane ? 1 : 0);
    if (!grimeLane && !spillLane) {
        Abort("no lane of the host holds the cleaned mark, so none sends its end");
        return;
    }
    // Each lane that holds the decal sends its end: the lane's own note, at this class and place.
    const bool sent = WaitFor([&] {
        return (!grimeLane || EndsOf(T::Lane::GrimeSent, *spot) >= 1) && (!spillLane || EndsOf(T::Lane::SpillSent, *spot) >= 1);
    }, kEndBoundS);
    if (!sent) {
        Abort(std::string("the host's ") + (grimeLane && EndsOf(T::Lane::GrimeSent, *spot) == 0 ? "grime" : "spill") +
              " lane holds the cleaned mark and sent no end of it");
        return;
    }
    Mark("tc_cleaned", std::string(grimeLane ? "1" : "0") + " " + (spillLane ? "1" : "0"));
    std::string result;
    if (!AwaitText("tc_result", result, 90)) return;
    unsigned m = 0, g = 0, s = 0;
    std::string late;
    if (!(std::istringstream(result) >> m >> g >> s >> late)) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the client's result is unreadable: %s", result.c_str());
        return;
    }
    size_t n = 0;
    OnGameThread([&] { n = AtSpot(*spot).size(); });
    UE_LOGI("spill-drill: twin_clean host=%zu client=%u grime_ends=%u spill_ends=%u", n, m, g, s);
    if (late[0] != '-') {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the client applied no end by its %s lane (host=%zu client=%u)", late.c_str(), n, m);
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
    if (!AwaitText("tc_cleaned", sent, 120) || sent == "ABORT") return;
    unsigned grimeLane = 0, spillLane = 0;
    if (!(std::istringstream(sent) >> grimeLane >> spillLane)) {
        RV::Say("spill-drill", RV::Outcome::Invalid, "twin_clean: the host's lanes are unreadable: %s", sent.c_str());
        return;
    }
    // Each lane the host sent an end by applies one here, of this class at this place: the lane's own note.
    const bool grimeIn = !grimeLane || WaitFor([&] { return EndsOf(T::Lane::GrimeApplied, spot) >= 1; }, kEndBoundS);
    const bool spillIn = !spillLane || WaitFor([&] { return EndsOf(T::Lane::SpillApplied, spot) >= 1; }, kEndBoundS);
    size_t m = 0;
    OnGameThread([&] { m = AtSpot(spot).size(); });
    const uint32_t grime = EndsOf(T::Lane::GrimeApplied, spot), spill = EndsOf(T::Lane::SpillApplied, spot);
    const char* late = grimeIn && spillIn ? "-" : !grimeIn && !spillIn ? "grime+spill" : !grimeIn ? "grime" : "spill";
    UE_LOGI("spill-drill: twin_clean client=%zu grime_ends=%u spill_ends=%u", m, grime, spill);
    Mark("tc_result", std::to_string(m) + " " + std::to_string(grime) + " " + std::to_string(spill) + " " + late);
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace harness::autotest::spill_drill
