// harness/autotest/autotest_spill_world.cpp -- TEST-ONLY: the spill drill's steps G and H, the marks a monster, a body and a
// poo leave on the ground; see autotest_spill.cpp.
// G. The host lets a falling body (fallingBody_C, the game's own: it falls, stains the ground with grime_blood2_C where it
//    strikes and ends) fall beside it; the client must hold each of its marks at its place once. The client then lets its own
//    copy fall: its marks must be removed, and no mark of it may reach the host. Red arm: world_blood_off.
// H. The host drops a poo (prop_poo_C) beside it: its splat (grime_poo_C) must lie on the client at its place. The client
//    drops its own: its splat must be removed. The client then walks onto that poo with the director: the splat of its own
//    step stays where it stepped and the host must hold it once; the host then drops a second poo, whose splat, sent after
//    the step's echo on the same ordered lane, must lie on the client with the step's, each once. Reds: poo_lane_off (the
//    impact's splat), poo_step_watch_off (the step's).
// The rejoin step carries these marks and the ones the host makes while the client is away and in its join window
// (HostMakesMarks, HostMarkRows). Red arm: blood_replay_off. Every step ends on an event and says FAIL the moment it is
// known, and then no later leg runs; a bound only says INVALID.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using PS::AwaitText;
using PS::Mark;

constexpr const wchar_t* kBodyPath = L"/Game/objects/misc/fallingBody.fallingBody_C";
constexpr const wchar_t* kPooPath = L"/Game/objects/prop_poo.prop_poo_C";
constexpr const wchar_t* kBlood = L"grime_blood2_C";
constexpr const wchar_t* kPoo = L"grime_poo_C";
constexpr float kDropCm = 300.f;   // a body or a poo is begun this high over the player's pivot: it falls and strikes the floor

// The marks this peer's own world steps made and that the rejoin step carries (the host's).
std::vector<ue_wrap::CachedObjRef> g_hostMarks;

coop::spill_sync::BloodTally Lane() {
    coop::spill_sync::BloodTally t{};
    OnGameThread([&] { t = coop::spill_sync::Blood(); });
    return t;
}

// A WaitFor predicate, so already on the game thread.
bool LaneDrained() {
    return coop::spill_sync::Blood().pending == 0;
}

// Says the verdict and tells every wait of the other peer to stop.
void EndW(RV::Outcome o, const std::string& why) {
    RV::Say("spill-drill", o, "world marks step: %s", why.c_str());
    for (const char* name : {"g_rows", "g_done", "h_rows", "h_step", "h_rows2", "h_done"}) Mark(name, "ABORT");
}

// The live decals of `cls` that `before` did not hold.
std::vector<void*> NewSince(const wchar_t* cls, const std::vector<void*>& before) {
    std::vector<void*> out;
    for (void* d : Decals(cls))
        if (std::find(before.begin(), before.end(), d) == before.end()) out.push_back(d);
    return out;
}

// A new actor of `path` at (dx, dy) from this player and kDropCm over it. Null when it did not spawn. Game thread.
void* SpawnBeside(const wchar_t* path, float dx, float dy) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(path);
    ue_wrap::FVector at{};
    if (!Me() || !cls || !E::TryGetActorLocation(Me(), at)) return nullptr;
    return E::SpawnActor(cls, {at.X + dx, at.Y + dy, at.Z + kDropCm});
}

void Record(const std::vector<void*>& marks) {
    OnGameThread([&] {
        for (void* d : marks) {
            ue_wrap::CachedObjRef ref;
            ref.Set(d);
            g_hostMarks.push_back(ref);
        }
    });
}

// A falling body begun beside this player, to its end: the marks it left that stand now (a client's own copy's may be gone
// already, which the lane's `removed` tally says). False when no body spawned or none ended.
bool BodyFalls(float dx, float dy, std::vector<void*>& marks) {
    std::vector<void*> before;
    ue_wrap::CachedObjRef body;
    bool spawned = false;
    OnGameThread([&] {
        before = Decals(kBlood);
        if (void* b = SpawnBeside(kBodyPath, dx, dy)) {
            body.Set(b);
            spawned = true;
        }
    });
    if (!spawned) return false;
    if (!WaitFor([&] { return body.Get() == nullptr; }, 30)) return false;   // the body ends on its strike
    OnGameThread([&] { marks = NewSince(kBlood, before); });
    return true;
}

// A poo begun beside this player: it falls and strikes, and the splats it left stand once it has come to rest (ten polls on
// the same place). `poo` holds the prop. False when none spawned or it never came to rest.
bool PooFalls(float dx, float dy, ue_wrap::CachedObjRef& poo, std::vector<void*>& splats, std::vector<void*>& before) {
    OnGameThread([&] {
        before = Decals(kPoo);
        if (void* p = SpawnBeside(kPooPath, dx, dy)) poo.Set(p);
    });
    ue_wrap::FVector last{};
    int calm = 0;
    if (!WaitFor([&] {
            void* p = poo.Get();
            ue_wrap::FVector at{};
            if (!p || !E::TryGetActorLocation(p, at)) return false;
            const float ex = at.X - last.X, ey = at.Y - last.Y, ez = at.Z - last.Z;
            calm = ex * ex + ey * ey + ez * ez < 1.f ? calm + 1 : 0;
            last = at;
            return calm >= 10;
        }, 60))
        return false;
    OnGameThread([&] { splats = NewSince(kPoo, before); });
    return true;
}

// The host's marks `marks` must have been taken by its lane since `t0`, every one.
bool HostLaneTook(const coop::spill_sync::BloodTally& t0, size_t marks, const char* what) {
    if (!WaitFor(LaneDrained, 30)) {
        EndW(RV::Outcome::Invalid, std::string("the host's lane never drained its ") + what);
        return false;
    }
    const uint32_t taken = Lane().taken - t0.taken;
    if (taken < marks) {
        EndW(RV::Outcome::Fail, std::string("the host's lane took ") + std::to_string(taken) + " of its " + std::to_string(marks) +
                                    " " + what + ": the others are the host's and no peer holds them");
        return false;
    }
    return true;
}

// The client's lane has met `count` words of the host's since `s0`: each was made here or refused (a class this process has not
// loaded), and the lane says which. The event the splats are read at; a bound only says INVALID.
bool Arrived(const coop::spill_sync::BloodTally& s0, size_t count, const char* what) {
    if (WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return (t.made_all - s0.made_all) + (t.refused - s0.refused) >= count;
        }, 60))
        return true;
    EndW(RV::Outcome::Invalid, std::string("the client's lane never met ") + what);
    return false;
}

// A host impact: a poo dropped, its splats recorded and told to the client as `mark`. Appends to `all`.
bool HostPoo(float dx, float dy, const char* mark, std::vector<void*>& all) {
    const coop::spill_sync::BloodTally t0 = Lane();
    ue_wrap::CachedObjRef poo;
    std::vector<void*> splats, before;
    if (!PooFalls(dx, dy, poo, splats, before)) {
        EndW(RV::Outcome::Invalid, "the host's poo never came to rest");
        return false;
    }
    if (splats.empty()) {
        EndW(RV::Outcome::Invalid, "the host's poo came to rest and left no splat");
        return false;
    }
    if (!HostLaneTook(t0, splats.size(), "poo splats")) return false;
    Record(splats);
    all.insert(all.end(), splats.begin(), splats.end());
    std::string rows;
    OnGameThread([&] { rows = Rows(splats); });
    UE_LOGI("spill-drill: the host's poo left %zu splat(s)", splats.size());
    if (mark) Mark(mark, rows);
    return true;
}

// The host's half of G.
bool BloodHost() {
    const coop::spill_sync::BloodTally t0 = Lane();
    std::vector<void*> start;
    OnGameThread([&] { start = Decals(kBlood); });
    std::vector<void*> marks;
    if (!BodyFalls(250.f, -120.f, marks)) {
        EndW(RV::Outcome::Invalid, "the host's falling body did not spawn or did not end");
        return false;
    }
    if (marks.empty()) {
        EndW(RV::Outcome::Invalid, "the host's falling body ended and left no blood mark");
        return false;
    }
    if (!HostLaneTook(t0, marks.size(), "blood marks")) return false;
    Record(marks);
    std::string rows;
    OnGameThread([&] { rows = Rows(marks); });
    UE_LOGI("spill-drill: the host's falling body left %zu blood mark(s)", marks.size());
    Mark("g_rows", rows);
    std::string done;
    if (!AwaitText("g_done", done, 120) || done == "ABORT") return false;
    // The client's own copy's marks were never sent: the host holds its own and nothing else.
    size_t news = 0;
    OnGameThread([&] { news = NewSince(kBlood, start).size(); });
    if (news != marks.size()) {
        EndW(RV::Outcome::Fail, "the host holds " + std::to_string(news) + " new blood marks where it made " +
                                    std::to_string(marks.size()));
        return false;
    }
    return true;
}

// The client's half of G: the host's marks, then its own copy's, which go.
bool BloodClient() {
    std::vector<void*> before;
    OnGameThread([&] { before = Decals(kBlood); });
    const coop::spill_sync::BloodTally t0 = Lane();
    std::string text;
    if (!AwaitText("g_rows", text, 120) || text == "ABORT") return false;
    const auto rows = ParseRows(text);
    if (!Arrived(t0, rows.size(), "the host's blood marks")) return false;
    bool here = false;
    OnGameThread([&] { here = AllHere(rows); LogOff("the client", rows); });
    if (!here) {
        EndW(RV::Outcome::Fail, "the client does not hold each of the host's blood marks at its place once");
        return false;
    }
    // Its own copy falls where the host's did not: the lane must remove every mark of it.
    const coop::spill_sync::BloodTally t1 = Lane();
    std::vector<void*> own, held;
    OnGameThread([&] { held = Decals(kBlood); });
    if (!BodyFalls(-250.f, 120.f, own)) {
        EndW(RV::Outcome::Invalid, "the client's own falling body did not spawn or did not end");
        return false;
    }
    if (!WaitFor(LaneDrained, 30)) {
        EndW(RV::Outcome::Invalid, "the client's lane never drained the marks of its own falling body");
        return false;
    }
    const uint32_t removed = Lane().removed - t1.removed;
    std::vector<void*> extra;
    OnGameThread([&] { extra = NewSince(kBlood, held); });
    if (!extra.empty()) {
        EndW(RV::Outcome::Fail, std::to_string(extra.size()) + " blood mark(s) of the client's own falling body stand on it");
        return false;
    }
    if (removed == 0) {
        EndW(RV::Outcome::Invalid, "the client's own falling body left no mark for the lane to remove");
        return false;
    }
    size_t news = 0;
    OnGameThread([&] { news = NewSince(kBlood, before).size(); });
    if (news != rows.size()) {
        EndW(RV::Outcome::Fail, "the client holds " + std::to_string(news) + " new blood marks where the host made " +
                                    std::to_string(rows.size()));
        return false;
    }
    UE_LOGI("spill-drill: PASS the client holds the host's %zu blood mark(s) once each and its own copy's %u were removed",
            rows.size(), removed);
    Mark("g_done");
    return true;
}

// The client's step on its own poo: the walk, then the event, the lane's taking (told to the host) or its removal (not told).
bool Step(const ue_wrap::CachedObjRef& poo, std::vector<void*>& stepRows) {
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* p = poo.Get();
        read = p && E::TryGetActorLocation(p, at);
    });
    if (!read) {
        EndW(RV::Outcome::Invalid, "the client's own poo is gone before its step");
        return false;
    }
    std::vector<void*> before;
    OnGameThread([&] { before = Decals(kPoo); });
    const coop::spill_sync::BloodTally t0 = Lane();
    if (!meet::WalkToPoint("spill-drill", at, 25.f, "the client's poo")) {
        EndW(RV::Outcome::Invalid, "the client could not walk onto its own poo");
        return false;
    }
    // The step's splat is spawned inside the poo's steppedOn: the lane either tells it to the host (taken) or removes it as a
    // copy's (removed), and one of the two happens in the frame it is seen.
    if (!WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return t.taken > t0.taken || t.removed > t0.removed;
        }, 60)) {
        EndW(RV::Outcome::Invalid, "no step of the client's player on its poo reached the lane");
        return false;
    }
    const coop::spill_sync::BloodTally t = Lane();
    if (t.taken <= t0.taken) {
        EndW(RV::Outcome::Fail, "the splat of the client's own step was removed as a copy's: the host was told nothing");
        return false;
    }
    OnGameThread([&] { stepRows = NewSince(kPoo, before); });
    return true;
}

// The host's half of H.
bool PooHost() {
    std::vector<void*> all, start;
    OnGameThread([&] { start = Decals(kPoo); });
    if (!HostPoo(250.f, 120.f, "h_rows", all)) return false;
    std::string stepText;
    if (!AwaitText("h_step", stepText, 240) || stepText == "ABORT") return false;
    const auto stepRows = ParseRows(stepText);
    if (!WaitFor([&] { return AllHere(stepRows); }, 60)) {
        EndW(RV::Outcome::Fail, "the host does not hold the splat of the client's step at its place once");
        return false;
    }
    if (!HostPoo(350.f, -60.f, "h_rows2", all)) return false;
    std::string done;
    if (!AwaitText("h_done", done, 120) || done == "ABORT") return false;
    // Its own splats and the one of the client's step, and nothing else: the client's own poo's was never sent, and the
    // step was made once.
    size_t news = 0;
    OnGameThread([&] { news = NewSince(kPoo, start).size(); });
    if (news != all.size() + stepRows.size()) {
        EndW(RV::Outcome::Fail, "the host holds " + std::to_string(news) + " new poo splats where its own " +
                                    std::to_string(all.size()) + " and the step's " + std::to_string(stepRows.size()) +
                                    " make " + std::to_string(all.size() + stepRows.size()));
        return false;
    }
    return true;
}

// The client's half of H.
bool PooClient() {
    std::vector<void*> start;
    OnGameThread([&] { start = Decals(kPoo); });
    const coop::spill_sync::BloodTally s0 = Lane();
    std::string text;
    if (!AwaitText("h_rows", text, 240) || text == "ABORT") return false;
    const auto rows = ParseRows(text);
    if (!Arrived(s0, rows.size(), "the host's poo splats")) return false;
    bool landed = false;
    OnGameThread([&] { landed = AllHere(rows); LogOff("the client", rows); });
    if (!landed) {
        EndW(RV::Outcome::Fail, "the client does not hold the splat of the host's poo at its place once");
        return false;
    }
    // Its own poo falls and strikes: its splat is a copy's, so the lane removes it; the poo stays for the step.
    const coop::spill_sync::BloodTally t0 = Lane();
    ue_wrap::CachedObjRef poo;
    std::vector<void*> own, before;
    if (!PooFalls(-250.f, 120.f, poo, own, before)) {
        EndW(RV::Outcome::Invalid, "the client's own poo never came to rest");
        return false;
    }
    if (!WaitFor(LaneDrained, 30)) {
        EndW(RV::Outcome::Invalid, "the client's lane never drained the splat of its own poo");
        return false;
    }
    std::vector<void*> extra;
    OnGameThread([&] { extra = NewSince(kPoo, before); });
    if (!extra.empty()) {
        EndW(RV::Outcome::Fail, std::to_string(extra.size()) + " splat(s) of the client's own poo stand on it");
        return false;
    }
    if (Lane().removed == t0.removed) {
        EndW(RV::Outcome::Invalid, "the client's own poo left no splat for the lane to remove");
        return false;
    }
    UE_LOGI("spill-drill: the splat of the client's own poo was removed");
    std::vector<void*> stepRows;
    if (!Step(poo, stepRows)) return false;
    if (stepRows.empty()) {
        EndW(RV::Outcome::Invalid, "the client's step left no splat standing");
        return false;
    }
    std::string stepText;
    OnGameThread([&] { stepText = Rows(stepRows); });
    UE_LOGI("spill-drill: the client's step left %zu splat(s), told to the host", stepRows.size());
    Mark("h_step", stepText);
    // The host's second poo is sent after the step's echo on the same ordered lane: when it lies here, a copy of the step's
    // that came back has too.
    std::string text2;
    if (!AwaitText("h_rows2", text2, 240) || text2 == "ABORT") return false;
    const auto rows2 = ParseRows(text2);
    if (!Arrived(s0, rows.size() + rows2.size(), "the host's second poo splats")) return false;
    bool landed2 = false;
    OnGameThread([&] { landed2 = AllHere(rows2); LogOff("the client", rows2); });
    if (!landed2) {
        EndW(RV::Outcome::Fail, "the client does not hold the splat of the host's second poo at its place once");
        return false;
    }
    size_t news = 0;
    bool stepOnce = false;
    OnGameThread([&] {
        news = NewSince(kPoo, start).size();
        stepOnce = AllHere(ParseRows(stepText));
    });
    if (!stepOnce) {
        EndW(RV::Outcome::Fail, "the splat of the client's own step does not stand once (a copy came back)");
        return false;
    }
    const size_t want = rows.size() + stepRows.size() + rows2.size();
    if (news != want) {
        EndW(RV::Outcome::Fail, "the client holds " + std::to_string(news) + " new poo splats where the host's and its own step make " +
                                    std::to_string(want));
        return false;
    }
    UE_LOGI("spill-drill: PASS the client holds the host's splats and the step's, once each, and none of its own poo's");
    Mark("h_done");
    return true;
}

}  // namespace

bool WorldHostStep() { return BloodHost() && PooHost(); }

bool WorldClientStep() { return BloodClient() && PooClient(); }

bool HostMakesMarks(const char* when) {
    const coop::spill_sync::BloodTally t0 = Lane();
    std::vector<void*> marks, all;
    if (!BodyFalls(-300.f, -200.f, marks) || marks.empty()) {
        EndW(RV::Outcome::Invalid, std::string("the host's falling body left no mark ") + when);
        return false;
    }
    if (!HostLaneTook(t0, marks.size(), "blood marks")) return false;
    Record(marks);
    if (!HostPoo(-350.f, 200.f, nullptr, all)) return false;
    UE_LOGI("spill-drill: the host made %zu blood mark(s) and %zu poo splat(s) %hs", marks.size(), all.size(), when);
    return true;
}

std::string HostMarkRows() {
    std::string rows;
    OnGameThread([&] {
        std::vector<void*> live;
        for (const ue_wrap::CachedObjRef& r : g_hostMarks)
            if (void* d = r.Get()) live.push_back(d);
        rows = Rows(live);
    });
    return rows;
}

}  // namespace harness::autotest::spill_drill
