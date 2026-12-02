// harness/autotest/autotest_spill_blood.cpp -- TEST-ONLY: the spill drill's step F, a bleeding body's blood; see
// autotest_spill.cpp. Each peer lets five drops of blood fall through the blood master, the client first. The other peer must
// hold every mark at its place once, and the bleeder's own marks must stay once each. Red arm: blood_lane_off.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace PS = harness::autotest::peer_signal;
using PS::AwaitText;
using PS::Mark;

// Every live blood decal, whatever its class (the blood master picks among grime_blood variants).
std::vector<void*> BloodDecals() {
    std::vector<void*> classes, out;
    ue_wrap::object_index::ForEachClass([](void* ctx, void* cls, void*) { static_cast<std::vector<void*>*>(ctx)->push_back(cls); },
                                        &classes);
    for (void* cls : classes) {
        if (!R::NameStartsWith(R::NameOf(cls), L"grime_blood")) continue;
        ue_wrap::object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &out);
    }
    return out;
}

// Five drops of blood let fall from 60 cm over this player through the blood master's own addParticle, as a bleeding body
// does; the marks they leave are the blood decals this world did not hold before. Empty when no drop ran.
std::vector<void*> Bleed() {
    std::vector<void*> before, made;
    int ran = 0;
    OnGameThread([&] {
        before = BloodDecals();
        void* master = nullptr;
        for (void* o : R::FindObjectsByClass(L"bloodDecalMaster_C"))
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) master = o;
        ue_wrap::FVector at{};
        void* const fn = master ? R::FindDispatchFunctionCached(R::ClassOf(master), L"addParticle") : nullptr;
        if (!fn || !Me() || !E::TryGetActorLocation(Me(), at)) return;
        for (int i = 0; i < 5; ++i) {
            ue_wrap::ParamFrame f(fn);
            const ue_wrap::FVector loc{at.X + 40.f * static_cast<float>(i - 2), at.Y + 30.f, at.Z + 60.f};
            const ue_wrap::FVector vel{0.f, 0.f, -200.f};
            if (f.valid() && f.Set<ue_wrap::FVector>(L"location", loc) && f.Set<ue_wrap::FVector>(L"velocity", vel) &&
                f.Set<float>(L"size", 1.f) && f.Set<int32_t>(L"type", 0) && ue_wrap::Call(master, f))
                ++ran;
        }
    });
    UE_LOGI("spill-drill: %d of 5 drops of blood let fall", ran);
    if (ran == 0) return made;
    // The drops fall and land: five new marks stand, which is the event the rows are read at.
    WaitFor([&] {
        made.clear();
        for (void* d : BloodDecals())
            if (std::find(before.begin(), before.end(), d) == before.end()) made.push_back(d);
        return made.size() >= 5;
    }, 15);
    return made;
}


// ---- F's two halves. Each ends on events (the lane's tally, a peer's mark), says FAIL the moment it is known and then no
// later leg runs; a bound only says INVALID, and a broken instrument (fewer than five marks, an unreadable tally) is INVALID.

coop::spill_sync::BloodTally Tally() {
    coop::spill_sync::BloodTally t{};
    OnGameThread([&] { t = coop::spill_sync::Blood(); });
    return t;
}

// Says the verdict of the run and tells the other peer's waits to stop.
void EndF(coop::rig_verdict::Outcome o, const std::string& why, const char* tellMark) {
    coop::rig_verdict::Say("spill-drill", o, "blood step: %s", why.c_str());
    Mark(tellMark, "ABORT");
}

// This peer bleeds, and its lane must take every mark. False when the run ends here.
bool BleedAndSend(const char* who, const char* tellMark, std::string& rows) {
    namespace RV = coop::rig_verdict;
    const coop::spill_sync::BloodTally t0 = Tally();
    std::vector<void*> bled = Bleed();
    if (bled.size() < 5) { EndF(RV::Outcome::Invalid, std::string(who) + ": fewer than five marks stood after five drops", tellMark); return false; }
    if (!WaitFor([&] { return coop::spill_sync::Blood().pending == 0; }, 30)) {
        EndF(RV::Outcome::Invalid, std::string(who) + "'s lane never took its marks", tellMark);
        return false;
    }
    const uint32_t taken = Tally().taken - t0.taken;
    if (taken < bled.size()) {
        EndF(RV::Outcome::Fail, std::string(who) + "'s lane took " + std::to_string(taken) + " of its " + std::to_string(bled.size()) +
                                    " blood marks", tellMark);
        return false;
    }
    OnGameThread([&] { rows = Rows(bled); });
    return true;
}

// The other peer's marks must be made here, once each, as the other peer's lane sent them.
bool HoldOthers(const char* who, const std::string& text, uint32_t made0, const char* tellMark) {
    namespace RV = coop::rig_verdict;
    const auto rows = ParseRows(text);
    if (!WaitFor([&] { return coop::spill_sync::Blood().made - made0 >= rows.size(); }, 30)) {
        EndF(RV::Outcome::Invalid, std::string(who) + " never made the other peer's marks", tellMark);
        return false;
    }
    bool here = false;
    OnGameThread([&] {
        here = AllHere(rows);
        LogOff(who, rows);
    });
    if (!here) {
        EndF(RV::Outcome::Fail, std::string(who) + " does not hold each of the other peer's blood marks at its place once", tellMark);
        return false;
    }
    UE_LOGI("spill-drill: PASS %s holds the other peer's %zu blood marks, once each", who, rows.size());
    return true;
}

}  // namespace

// F on the host: the client bleeds and its marks must be made here; then the host bleeds. False ends the run.
bool BloodHostStep() {
    const uint32_t made0 = Tally().made;
    std::string f1;
    if (!AwaitText("f1_rows", f1, 90) || f1 == "ABORT") return false;
    if (!HoldOthers("the host", f1, made0, "f2_rows")) return false;
    std::string rows;
    if (!BleedAndSend("the host", "f2_rows", rows)) return false;
    Mark("f2_rows", rows);
    std::string done;
    return AwaitText("f_done", done, 60) && done != "ABORT";
}

// F on the client: it bleeds first; then the host's marks must be made here once each, and so must its own (a copy the host
// echoed back would have come before the host's marks on the same ordered lane). False ends the run.
bool BloodClientStep() {
    namespace RV = coop::rig_verdict;
    const uint32_t made0 = Tally().made;
    std::string own;
    if (!BleedAndSend("the client", "f1_rows", own)) return false;
    Mark("f1_rows", own);
    std::string f2;
    if (!AwaitText("f2_rows", f2, 90) || f2 == "ABORT") return false;
    if (!HoldOthers("the client", f2, made0, "f_done")) return false;
    bool once = false;
    OnGameThread([&] { once = AllHere(ParseRows(own)); });
    if (!once) {
        EndF(RV::Outcome::Fail, "the client's own blood marks are not each standing once (a copy came back)", "f_done");
        return false;
    }
    Mark("f_done");
    return true;
}

}  // namespace harness::autotest::spill_drill
