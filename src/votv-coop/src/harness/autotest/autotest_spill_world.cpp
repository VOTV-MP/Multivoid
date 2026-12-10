// harness/autotest/autotest_spill_world.cpp -- TEST-ONLY: the spill drill's step G, the marks a body leaves on the ground, and the
// reads the world steps share with step H (autotest_spill_poo.cpp); see autotest_spill.cpp.
// G. The host lets a falling body (fallingBody_C, the game's own: it falls, stains the ground with grime_blood2_C where it
//    strikes and ends) fall beside it; the client must hold each of its marks at its place once. The client then lets its own
//    copy fall: its marks must be removed, and no mark of it may reach the host. Red arm: world_blood_off.
// The rejoin step carries these marks, the client's step splat, and the ones the host makes while the client is away and in its
// join window (HostMakesMarks, HostMarkRows); the host's poo props are destroyed after each, so the joiner meets none. Red arm:
// blood_replay_off. Every step ends on an event and says FAIL the moment it is known, and then no later leg runs; a bound only
// says INVALID.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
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
constexpr const wchar_t* kBlood = L"grime_blood2_C";
constexpr float kDropCm = 300.f;   // a body or a poo is begun this high over the player's pivot: it falls and strikes the floor

// The marks this peer's own world steps made and that the rejoin step carries (the host's).
std::vector<ue_wrap::CachedObjRef> g_hostMarks;

// The reach of a falling body's own marks around its spot, for every count of them (the marks a step takes, and the ones it
// holds new). A chip pile's mark at world load lies 500 m from the host's body (50038 cm: (-54806 22928) against (-37445 69858),
// rig run gt7, layer_join_a-HOST.log :15936 and :15962) and falls in the same window when a peer stages alone. A body's own marks
// landed 0 cm from its spot in every gt6 and gt7 host log, so the reach is the 500 cm floor, far under the chip pile's.
constexpr float kBodyMarkCm = 500.f;

}  // namespace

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
    for (const char* name : {"g_rows", "g_done", "h_rows", "h_own", "h_poo", "h_step", "h_rows2", "h_done", "e_rows"}) Mark(name, "ABORT");
}

// The live decals of `cls` that `before` did not hold; with `near`, only those within `cm` of it on the ground plane.
std::vector<void*> NewSince(const wchar_t* cls, const std::vector<void*>& before, const ue_wrap::FVector* near, float cm) {
    std::vector<void*> out;
    for (void* d : Decals(cls)) {
        ue_wrap::FVector at{};
        if (std::find(before.begin(), before.end(), d) != before.end()) continue;
        if (!near || (E::TryGetActorLocation(d, at) && std::hypot(at.X - near->X, at.Y - near->Y) <= cm)) out.push_back(d);
    }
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

// The host's marks `marks` must have been taken by its lane since `t0`, every one.
bool HostLaneTook(const coop::spill_sync::BloodTally& t0, size_t marks, const char* what, bool poo) {
    if (!WaitFor(LaneDrained, 30)) {
        EndW(RV::Outcome::Invalid, std::string("the host's lane never drained its ") + what);
        return false;
    }
    const coop::spill_sync::BloodTally t = Lane();
    const uint32_t taken = poo ? t.poo_taken - t0.poo_taken : t.taken - t0.taken;
    if (taken < marks) {
        EndW(RV::Outcome::Fail, "the host's lane took " + std::to_string(taken) + " of its " + std::to_string(marks) + " " + what +
                                    (poo ? "" : " within " + std::to_string(int(kBodyMarkCm)) + " cm of its body"));
        return false;
    }
    return true;
}

// The client's lane has met `count` words of the host's of one kind (a poo's splats, or blood) since `s0`: each was made here or
// refused (a class this process has not loaded), and the lane says which. The event the splats are read at; a bound only says
// INVALID.
bool Arrived(const coop::spill_sync::BloodTally& s0, size_t count, const char* what, bool poo) {
    if (!WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return poo ? (t.poo_made - s0.poo_made) + (t.poo_refused - s0.poo_refused) >= count
                       : (t.made - s0.made) + (t.refused - s0.refused) >= count;
        }, 60)) {
        EndW(RV::Outcome::Invalid, std::string("the client's lane never met ") + what);
        return false;
    }
    const coop::spill_sync::BloodTally t = Lane();
    const uint32_t refused = poo ? t.poo_refused - s0.poo_refused : t.refused - s0.refused;
    if (refused > 0) {   // a refusal is the lane's own verdict on the word: said at once
        EndW(RV::Outcome::Fail, std::string("the client's lane refused ") + std::to_string(refused) + " of " + what);
        return false;
    }
    return true;
}

namespace {

// A falling body begun beside this player, to its end: the marks within kBodyMarkCm of its spot that stand now (a client's own
// copy's may be gone already, which the lane's `removed` tally says); `spotOut`, when given, is the spot. False, with the cause in
// `why` (finishing "the falling body ..."), when no body spawned, its spot could not be read, or none ended.
bool BodyFalls(float dx, float dy, std::vector<void*>& marks, std::string& why, ue_wrap::FVector* spotOut = nullptr) {
    std::vector<void*> before;
    ue_wrap::CachedObjRef body;
    ue_wrap::FVector spot{};
    bool spotRead = false;
    OnGameThread([&] {
        before = Decals(kBlood);
        if (void* b = SpawnBeside(kBodyPath, dx, dy)) {
            body.Set(b);
            spotRead = E::TryGetActorLocation(b, spot);
        }
    });
    if (!body.Raw()) {
        why = "did not spawn";
        return false;
    }
    if (!spotRead) {
        why = "spawned and its place could not be read, so its marks have no spot to be told by";
        return false;
    }
    if (!WaitFor([&] { return body.Get() == nullptr; }, 30)) {   // the body ends on its strike
        why = "did not end";
        return false;
    }
    OnGameThread([&] { marks = NewSince(kBlood, before, &spot, kBodyMarkCm); });
    if (spotOut) *spotOut = spot;
    return true;
}

constexpr float kHostBodyDx = 250.f, kHostBodyDy = -120.f;   // where the host's falling body begins, beside the host

// The host's falling body beside it, to its end: its blood marks taken by the host's lane and recorded for the rejoin step. False
// (the verdict said) when no body spawned or ended, it left no mark, or the lane took fewer than it left; `spot` is its spot.
bool HostBody(std::vector<void*>& marks, ue_wrap::FVector* spot = nullptr) {
    const coop::spill_sync::BloodTally t0 = Lane();
    std::string why;
    if (!BodyFalls(kHostBodyDx, kHostBodyDy, marks, why, spot)) {
        EndW(RV::Outcome::Invalid, "the host's falling body " + why);
        return false;
    }
    if (marks.empty()) {
        EndW(RV::Outcome::Invalid, "the host's falling body ended and left no blood mark");
        return false;
    }
    if (!HostLaneTook(t0, marks.size(), "blood marks", false)) return false;
    Record(marks);
    UE_LOGI("spill-drill: the host's falling body left %zu blood mark(s)", marks.size());
    return true;
}

// The host's half of G; `await` waits for the client's word: AwaitText for the spill drills, the grime arms' stop-aware one.
bool BloodHost(StageAwait await) {
    std::vector<void*> start;
    OnGameThread([&] { start = Decals(kBlood); });
    std::vector<void*> marks;
    ue_wrap::FVector spot{};
    if (!HostBody(marks, &spot)) return false;
    std::string rows;
    OnGameThread([&] { rows = Rows(marks); });
    Mark("g_rows", rows);
    std::string done;
    if (!await("g_done", done, 120) || done == "ABORT") return false;
    // The client's own copy's marks were never sent: the host holds its own and nothing else, counted by the rule the marks were,
    // round its body and round the client's (the client's word carries that spot).
    ue_wrap::FVector clientSpot{};
    std::istringstream word(done);
    if (!(word >> clientSpot.X >> clientSpot.Y >> clientSpot.Z)) {
        EndW(RV::Outcome::Invalid, "the client's word did not carry the spot of its own falling body: " + done);
        return false;
    }
    size_t news = 0, leaked = 0;
    OnGameThread([&] {
        news = NewSince(kBlood, start, &spot, kBodyMarkCm).size();
        for (void* d : NewSince(kBlood, start, &clientSpot, kBodyMarkCm))   // the host's own marks are not a leak where the two reaches meet
            if (std::find(marks.begin(), marks.end(), d) == marks.end()) ++leaked;
    });
    if (news != marks.size()) {
        EndW(RV::Outcome::Fail, "the host holds " + std::to_string(news) + " new blood marks within " +
                                    std::to_string(int(kBodyMarkCm)) + " cm of its body where it made " + std::to_string(marks.size()));
        return false;
    }
    if (leaked > 0) {
        EndW(RV::Outcome::Fail, "the host holds " + std::to_string(leaked) + " new blood mark(s) within " +
                                    std::to_string(int(kBodyMarkCm)) + " cm of the client's own falling body, whose marks were never sent");
        return false;
    }
    return true;
}

// The client's half of G: the host's marks, then its own copy's, which go. `await` as in BloodHost.
bool BloodClient(StageAwait await) {
    std::vector<void*> before;
    OnGameThread([&] { before = Decals(kBlood); });
    const coop::spill_sync::BloodTally t0 = Lane();
    std::string text;
    if (!await("g_rows", text, 120) || text == "ABORT") return false;
    const auto rows = ParseRows(text);
    if (!Arrived(t0, rows.size(), "the host's blood marks", false)) return false;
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
    std::string why;
    ue_wrap::FVector ownSpot{};
    if (!BodyFalls(-250.f, 120.f, own, why, &ownSpot)) {
        EndW(RV::Outcome::Invalid, "the client's own falling body " + why);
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
    OnGameThread([&] {
        for (void* d : NewSince(kBlood, before)) {   // the marks of the host's body: those within the reach of one of its rows
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(d, at)) continue;
            for (const Row& r : rows)
                if (std::hypot(at.X - r.at.X, at.Y - r.at.Y) <= kBodyMarkCm) {
                    ++news;
                    break;
                }
        }
    });
    if (news != rows.size()) {
        EndW(RV::Outcome::Fail, "the client holds " + std::to_string(news) + " new blood marks within " +
                                    std::to_string(int(kBodyMarkCm)) + " cm of the host's where the host made " +
                                    std::to_string(rows.size()));
        return false;
    }
    UE_LOGI("spill-drill: PASS the client holds the host's %zu blood mark(s) once each and its own copy's %u were removed",
            rows.size(), removed);
    char ownText[96];
    std::snprintf(ownText, sizeof(ownText), "%.1f %.1f %.1f", static_cast<double>(ownSpot.X), static_cast<double>(ownSpot.Y),
                  static_cast<double>(ownSpot.Z));
    Mark("g_done", ownText);   // the host counts what leaked round this spot
    return true;
}

}  // namespace

bool WorldHostStep() { return BloodHost(AwaitText) && PooHost(); }

bool WorldClientStep() { return BloodClient(AwaitText) && PooClient(); }

bool TwinStageHost(StageAwait await) { return BloodHost(await); }

bool TwinStageClient(StageAwait await) { return BloodClient(await); }

bool TwinStageSolo() {
    std::vector<void*> marks;
    return HostBody(marks);
}

bool TwinLayerBody(const ue_wrap::FVector& origin, std::vector<void*>& marks) {
    const coop::spill_sync::BloodTally t0 = Lane();
    // The body begins over the place the first began over, though the host has walked since: its offsets are taken from where it stands.
    ue_wrap::FVector now{};
    bool read = false;
    OnGameThread([&] { read = Me() && E::TryGetActorLocation(Me(), now); });
    if (!read) {
        EndW(RV::Outcome::Invalid, "the host's place is unread, so the second falling body has no place to begin");
        return false;
    }
    std::string why;
    const bool fell = BodyFalls(origin.X + kHostBodyDx - now.X, origin.Y + kHostBodyDy - now.Y, marks, why);
    if (!fell || marks.empty()) {
        EndW(RV::Outcome::Invalid, "the host's second falling body " + (fell ? std::string("left no blood mark") : why));
        return false;
    }
    if (!HostLaneTook(t0, marks.size(), "second blood marks", false)) return false;
    Record(marks);
    return true;
}

bool FenceBody(const ue_wrap::FVector& clear, size_t& marks, std::string& why) {
    constexpr float kOffCm = 250.f;     // the body begins this far beside the host, on the side away from the strokes
    constexpr float kClearCm = 150.f;   // a stroke's sphere reaches 20 cm, and the player's trace may land 10 cm off the place
    const coop::spill_sync::BloodTally t0 = Lane();
    ue_wrap::FVector now{};
    bool read = false;
    OnGameThread([&] { read = Me() && E::TryGetActorLocation(Me(), now); });
    if (!read) {
        why = "the host's place is unread, so the fence's falling body has no place to begin";
        return false;
    }
    float ax = now.X - clear.X, ay = now.Y - clear.Y;
    const float len = std::sqrt(ax * ax + ay * ay);
    ax = len < 1.f ? 1.f : ax / len;
    ay = len < 1.f ? 0.f : ay / len;
    std::vector<void*> body;
    std::string cause;
    const bool fell = BodyFalls(ax * kOffCm, ay * kOffCm, body, cause);
    if (!fell || body.empty()) {
        why = "the fence's falling body " + (fell ? std::string("left no blood mark") : cause);
        return false;
    }
    if (!WaitFor(LaneDrained, 30)) {
        why = "the host's lane never drained the fence's blood marks";
        return false;
    }
    const uint32_t taken = Lane().taken - t0.taken;
    if (taken < body.size()) {
        why = "the host's lane took " + std::to_string(taken) + " of the fence's " + std::to_string(body.size()) + " blood marks";
        return false;
    }
    bool near = false;
    OnGameThread([&] {
        for (void* d : body) {
            ue_wrap::FVector l{};
            if (!E::TryGetActorLocation(d, l)) continue;
            const float dx = l.X - clear.X, dy = l.Y - clear.Y, dz = l.Z - clear.Z;
            near = near || dx * dx + dy * dy + dz * dz < kClearCm * kClearCm;
        }
    });
    if (near) {
        why = "a mark of the fence's falling body lies within 1.5 m of the strokes";
        return false;
    }
    marks = body.size();
    return true;
}

bool HostMakesMarks(const char* when) {
    const coop::spill_sync::BloodTally t0 = Lane();
    std::vector<void*> marks, all;
    std::string why;
    const bool fell = BodyFalls(-300.f, -200.f, marks, why);
    if (!fell || marks.empty()) {
        EndW(RV::Outcome::Invalid, "the host's falling body " + (fell ? std::string("left no mark") : why) + " " + when);
        return false;
    }
    if (!HostLaneTook(t0, marks.size(), "blood marks", false)) return false;
    Record(marks);
    if (!HostPoo(-350.f, 200.f, nullptr, all)) return false;
    UE_LOGI("spill-drill: the host made %zu blood mark(s) and %zu poo splat(s) %hs", marks.size(), all.size(), when);
    DestroyPooProps();   // the splats stay for the rejoin; a poo prop left lying would reach the joiner and load the class itself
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
