// harness/autotest/autotest_spill_world.cpp -- TEST-ONLY: the spill drill's steps G and H, the marks a monster, a body and a
// poo leave on the ground; see autotest_spill.cpp.
// G. The host lets a falling body (fallingBody_C, the game's own: it falls, stains the ground with grime_blood2_C where it
//    strikes and ends) fall beside it; the client must hold each of its marks at its place once. The client then lets its own
//    copy fall: its marks must be removed, and no mark of it may reach the host. Red arm: world_blood_off.
// H. The host drops a poo (prop_poo_C) beside it: its splat (grime_poo_C) must lie on the client at its place. The client
//    drops its own: its splat must be removed. The host then makes the game's own poo (its poo effect ends) and the client
//    walks to it with the director and dispatches the poo's own steppedOn with its player: the splat of its own step stays
//    where it stepped and the host must hold it once; the host drops a second poo, whose splat, sent after the step's echo on
//    the same ordered lane, must lie on the client with the step's, each once. Reds: poo_lane_off (the impact's splat),
//    poo_step_watch_off (the step's).
// The rejoin step carries these marks, the client's step splat, and the ones the host makes while the client is away and in its
// join window (HostMakesMarks, HostMarkRows); the host's poo props are destroyed after each, so the joiner meets none. Red arm:
// blood_replay_off. Every step ends on an event and says FAIL the moment it is known, and then no later leg runs; a bound only
// says INVALID.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/actors/effects.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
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
    for (const char* name : {"g_rows", "g_done", "h_rows", "h_own", "h_poo", "h_step", "h_rows2", "h_done", "e_rows"}) Mark(name, "ABORT");
}

// The live decals of `cls` that `before` did not hold; with `near`, only those within `cm` of it on the ground plane.
std::vector<void*> NewSince(const wchar_t* cls, const std::vector<void*>& before, const ue_wrap::FVector* near = nullptr, float cm = 0.f) {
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

// The reach of a falling body's own marks around its spot. A chip pile's mark at world load (17 km off) falls in the same window
// when a peer stages alone. Measured on the host logs of rig runs gt6 and gt7: 0 cm for the host's bodies, at most 39 cm for the
// ones begun beside it (the host's place read a poll stale); twice that is under the 500 cm floor.
constexpr float kBodyMarkCm = 500.f;

// A falling body begun beside this player, to its end: the marks within kBodyMarkCm of its spot that stand now (a client's own
// copy's may be gone already, which the lane's `removed` tally says). False when no body spawned or none ended.
bool BodyFalls(float dx, float dy, std::vector<void*>& marks) {
    std::vector<void*> before;
    ue_wrap::CachedObjRef body;
    ue_wrap::FVector spot{};
    OnGameThread([&] {
        before = Decals(kBlood);
        if (void* b = SpawnBeside(kBodyPath, dx, dy)) {
            body.Set(b);
            E::TryGetActorLocation(b, spot);
        }
    });
    if (!body.Raw() || !WaitFor([&] { return body.Get() == nullptr; }, 30)) return false;   // the body ends on its strike
    OnGameThread([&] { marks = NewSince(kBlood, before, &spot, kBodyMarkCm); });
    return true;
}

// Rests when ten polls in a row read the same place. A WaitFor of its own: false when the prop is gone or never settles.
bool WaitRest(const ue_wrap::CachedObjRef& poo) {
    ue_wrap::FVector last{};
    int calm = 0;
    return WaitFor([&] {
        void* p = poo.Get();
        ue_wrap::FVector at{};
        if (!p || !E::TryGetActorLocation(p, at)) return false;
        const float ex = at.X - last.X, ey = at.Y - last.Y, ez = at.Z - last.Z;
        calm = ex * ex + ey * ey + ez * ez < 1.f ? calm + 1 : 0;
        last = at;
        return calm >= 10;
    }, 60);
}

constexpr float kFellCm = 30.f;   // a poo that has dropped this far from where it began has left its spawn point

// A poo begun beside this player: it falls and strikes, and the splats it left stand once it has come to rest (ten polls on
// the same place). `poo` holds the prop. The strike is an event: the game's splat standing, or the lane's taking of it (the host)
// or removal of it (a client, in the frame the splat is seen, before a poll can read it). With the lane off the splat stands
// and is the strike, so a red arm of the lane reaches its own verdict. A poo is not judged at rest until it has fallen, since
// one that has not begun to fall also reads still. The game's rule for a splat (comp_physicsImpact hitCpp: an impulse over 10,
// prop_poo's hit handler: over 25, then a trace for the ground) is met by any drop of this height, so a poo that falls and
// rests unstruck is dropped once more, a new phase decided on the same events (the game does not always lay a splat for a
// drop); only a second rest is the drill's INVALID, with its heights. False, the verdict said, when none spawned, it ended,
// it never fell or struck, or it rested unstruck twice.
bool PooFalls(float dx, float dy, ue_wrap::CachedObjRef& poo, std::vector<void*>& splats, std::vector<void*>& before) {
    bool struck = false, gone = false, rested = false, fell = false;
    ue_wrap::FVector from{}, last{}, at{};
    for (int drop = 1; drop <= 2; ++drop) {
        coop::spill_sync::BloodTally t0{};
        struck = gone = rested = fell = false;
        last = {};
        int calm = 0;
        poo.Reset();
        OnGameThread([&] {
            before = Decals(kPoo);
            t0 = coop::spill_sync::Blood();
            if (void* p = SpawnBeside(kPooPath, dx, dy)) {
                poo.Set(p);
                E::TryGetActorLocation(p, from);
            }
        });
        if (!poo.Raw()) {
            EndW(RV::Outcome::Invalid, "the poo did not spawn");
            return false;
        }
        if (!WaitFor([&] {
                const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
                if (t.poo_taken > t0.poo_taken || t.poo_removed > t0.poo_removed || !NewSince(kPoo, before).empty()) return struck = true;
                void* p = poo.Get();
                if (!p || !E::TryGetActorLocation(p, at)) return gone = true;
                fell = fell || from.Z - at.Z > kFellCm;
                const float ex = at.X - last.X, ey = at.Y - last.Y, ez = at.Z - last.Z;
                calm = fell && ex * ex + ey * ey + ez * ez < 1.f ? calm + 1 : 0;
                last = at;
                return rested = calm >= 10;
            }, 60)) {
            EndW(RV::Outcome::Invalid, fell ? "the poo fell and never came to rest or struck" : "the poo never fell or struck");
            return false;
        }
        if (gone) {
            EndW(RV::Outcome::Invalid, "the poo ended before it struck");
            return false;
        }
        if (!rested) break;
        UE_LOGI("spill-drill: the poo began at z=%.0f and rested at z=%.0f with no impact taken (drop %d of 2)", from.Z, at.Z, drop);
        if (drop == 2) {
            EndW(RV::Outcome::Invalid, "the poo fell to rest without striking twice: the game laid no splat for the lane to take");
            return false;
        }
        OnGameThread([&] {
            if (void* p = poo.Get()) E::DestroyActor(p);   // the unstruck prop is not left lying beside the next drop
        });
    }
    if (!WaitRest(poo)) {   // the strike is the first of the bounces: the splats stand when it has stopped
        EndW(RV::Outcome::Invalid, "the poo struck and never came to rest");
        return false;
    }
    OnGameThread([&] { splats = NewSince(kPoo, before); });
    return true;
}

// The poos of the game, whatever their kind (the effect leaves a prop_poo_Child_C): the live props that `before` did not hold.
std::vector<void*> PooProps(const std::vector<void*>& before) {
    std::vector<void*> out = NewSince(L"prop_poo_Child_C", before);
    for (void* d : NewSince(L"prop_poo_C", before)) out.push_back(d);
    return out;
}

// The game's own poo: this player's poo effect is added and then ended, which is what the game's removeEffect does when a
// poisoning runs out: the effect's own graph spawns a prop_poo_Child_C at this player's feet. `poo` is that prop once it
// has come to rest and `splats` the splats it left. False, with the reason said, when it did not come.
bool Poops(ue_wrap::CachedObjRef& poo, ue_wrap::FVector& at, std::vector<void*>& splats) {
    std::vector<void*> props, before;
    bool added = false, removed = false;
    OnGameThread([&] {
        before = Decals(kPoo);
        props = PooProps({});
        added = ue_wrap::effects::Add(L"poo", 1.f, 5.f);
        removed = added && ue_wrap::effects::Remove(L"poo");
    });
    if (!added || !removed) {
        EndW(RV::Outcome::Invalid, "this player's poo effect could not be added and ended");
        return false;
    }
    if (!WaitFor([&] {
            const std::vector<void*> made = PooProps(props);
            if (made.empty()) return false;
            poo.Set(made.front());
            return true;
        }, 60)) {
        EndW(RV::Outcome::Invalid, "the poo effect left no poo prop");
        return false;
    }
    if (!WaitRest(poo)) {
        EndW(RV::Outcome::Invalid, "the effect's poo never came to rest");
        return false;
    }
    bool read = false;
    OnGameThread([&] {
        void* p = poo.Get();
        read = p && E::TryGetActorLocation(p, at);
        splats = NewSince(kPoo, before);
    });
    if (!read) {
        EndW(RV::Outcome::Invalid, "the effect's poo is gone before it is read");
        return false;
    }
    return true;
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

// A host impact: a poo dropped, its splats recorded and told to the client as `mark`. Appends to `all`.
// A drop that struck but left no splat standing is dropped once more, as PooFalls drops one that rested unstruck; only a second
// miss is INVALID.
bool HostPoo(float dx, float dy, const char* mark, std::vector<void*>& all) {
    coop::spill_sync::BloodTally t0{};
    std::vector<void*> splats;
    for (int drop = 1;; ++drop) {
        ue_wrap::CachedObjRef poo;
        std::vector<void*> before;
        t0 = Lane();
        splats.clear();
        if (!PooFalls(dx, dy, poo, splats, before)) return false;
        if (!splats.empty()) break;
        UE_LOGI("spill-drill: the host's poo came to rest and left no splat (drop %d of 2)", drop);
        if (drop == 2) {
            EndW(RV::Outcome::Invalid, "the host's poo came to rest and left no splat twice");
            return false;
        }
        OnGameThread([&] {
            if (void* p = poo.Get()) E::DestroyActor(p);   // the prop that left nothing is not left lying beside the next drop
        });
    }
    if (!HostLaneTook(t0, splats.size(), "poo splats", true)) return false;
    Record(splats);
    all.insert(all.end(), splats.begin(), splats.end());
    std::string rows;
    OnGameThread([&] { rows = Rows(splats); });
    UE_LOGI("spill-drill: the host's poo left %zu splat(s)", splats.size());
    if (mark) Mark(mark, rows);
    return true;
}

constexpr float kHostBodyDx = 250.f, kHostBodyDy = -120.f;   // where the host's falling body begins, beside the host

// The host's falling body beside it, to its end: its blood marks taken by the host's lane and recorded for the rejoin step. False
// (the verdict said) when no body spawned or ended, it left no mark, or the lane took fewer than it left.
bool HostBody(std::vector<void*>& marks) {
    const coop::spill_sync::BloodTally t0 = Lane();
    if (!BodyFalls(kHostBodyDx, kHostBodyDy, marks)) {
        EndW(RV::Outcome::Invalid, "the host's falling body did not spawn or did not end");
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
    if (!HostBody(marks)) return false;
    std::string rows;
    OnGameThread([&] { rows = Rows(marks); });
    Mark("g_rows", rows);
    std::string done;
    if (!await("g_done", done, 120) || done == "ABORT") return false;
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

// The poo's own steppedOn, dispatched with this player as the slip drill dispatches a peel's (autotest_slip.cpp, the faithful
// trigger): the game's own function runs, which the lane's watch sees. A footstep reaches it only once a stride (the footstep
// accumulator, one per 150 cm), which an arrival does not wait for.
bool DispatchSteppedOn(const ue_wrap::CachedObjRef& poo) {
    bool sent = false;
    OnGameThread([&] {
        void* p = poo.Get();
        void* me = Me();
        void* const fn = p && me && R::IsLive(p) && R::IsLive(me) ? R::FindDispatchFunctionCached(R::ClassOf(p), L"steppedOn") : nullptr;
        ue_wrap::ParamFrame f(fn);
        if (fn && f.valid() && f.SetRaw(L"player", &me, sizeof(me))) sent = ue_wrap::Call(p, f);
    });
    return sent;
}

constexpr float kBesidePooCm = 100.f;  // within reach of the poo, past its collision

// The client's step on its own poo: the walk, then the poo's own steppedOn, then the event, the lane's taking (told to the host)
// or its removal (not told).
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
    // Beside the poo, not on it: the poo is solid, so the capsule stops about 40 cm from its centre (rig c2 p1: the director
    // held at 40 cm for its whole budget) and a smaller reach can never be met. The step is the poo's own steppedOn below.
    if (!meet::WalkToPoint("spill-drill", at, kBesidePooCm, "the client's poo")) {
        EndW(RV::Outcome::Invalid, "the client could not walk beside its own poo");
        return false;
    }
    // A footstep on the way may have stepped already: those splats are told too, and stand in the rows below; the step this
    // drill makes is counted from here.
    if (!WaitFor(LaneDrained, 30)) {
        EndW(RV::Outcome::Invalid, "the client's lane never drained before the step");
        return false;
    }
    const coop::spill_sync::BloodTally t0 = Lane();
    if (!DispatchSteppedOn(poo)) {
        EndW(RV::Outcome::Invalid, "the poo's steppedOn could not be dispatched with the client's player");
        return false;
    }
    // The step's splat is spawned inside the poo's steppedOn: the lane either tells it to the host (taken) or removes it as a
    // copy's (removed), and one of the two happens in the frame it is seen.
    if (!WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return t.poo_taken > t0.poo_taken || t.poo_removed > t0.poo_removed;
        }, 60)) {
        EndW(RV::Outcome::Invalid, "the poo's own steppedOn left no splat for the lane to take or remove");
        return false;
    }
    const coop::spill_sync::BloodTally t = Lane();
    if (t.poo_taken <= t0.poo_taken) {
        EndW(RV::Outcome::Fail, "the splat of the client's own step was removed as a copy's: the host was told nothing");
        return false;
    }
    OnGameThread([&] { stepRows = NewSince(kPoo, before); });
    return true;
}

// The host's poo props, gone (the effect's and the impacts'): their splats stay, and a client that joins after this meets no poo,
// so the class a replayed splat names is one its process has not loaded and the lane's table must load it.
void DestroyPooProps() {
    size_t n = 0;
    OnGameThread([&] {
        for (void* p : PooProps({})) {
            E::DestroyActor(p);
            ++n;
        }
    });
    UE_LOGI("spill-drill: the host's %zu poo prop(s) destroyed", n);
}

// The host's half of H.
bool PooHost() {
    std::vector<void*> all, start, hostDecals;
    coop::spill_sync::BloodTally h0{};
    OnGameThread([&] { start = Decals(kPoo); });
    if (!HostPoo(250.f, 120.f, "h_rows", all)) return false;
    // The client's own poo falls next; then the game's own poo, which the client walks to and steps on.
    std::string own;
    if (!AwaitText("h_own", own, 240) || own == "ABORT") return false;
    {
        const coop::spill_sync::BloodTally t0 = Lane();
        ue_wrap::CachedObjRef poo;
        ue_wrap::FVector at{};
        std::vector<void*> splats;
        if (!Poops(poo, at, splats)) return false;
        if (!splats.empty()) {
            if (!HostLaneTook(t0, splats.size(), "poo splats", true)) return false;
            Record(splats);
            all.insert(all.end(), splats.begin(), splats.end());
        }
        // The poo's own place goes first, as a row of a class no decal has, then the splats it left.
        std::string rows;
        OnGameThread([&] {
            rows = Rows(splats);
            hostDecals = Decals(kPoo);   // what the client's step adds to the host is read against this
        });
        h0 = Lane();
        char head[96];
        std::snprintf(head, sizeof(head), "prop_poo %.3f %.3f %.3f", at.X, at.Y, at.Z);
        UE_LOGI("spill-drill: the game's poo lies at (%.0f %.0f %.0f), with %zu splat(s)", at.X, at.Y, at.Z, splats.size());
        Mark("h_poo", rows.empty() ? std::string(head) : std::string(head) + " " + rows);
    }
    std::string stepText;
    if (!AwaitText("h_step", stepText, 240) || stepText == "ABORT") return false;
    const auto stepRows = ParseRows(stepText);
    // The host's lane met the client's step when it made the splat from the intent or refused it; a bound only says INVALID.
    if (!WaitFor([&] {
            const coop::spill_sync::BloodTally t = coop::spill_sync::Blood();
            return t.poo_made - h0.poo_made >= stepRows.size() || t.refused_all > h0.refused_all;
        }, 60)) {
        EndW(RV::Outcome::Invalid, "the host's lane met no intent for the client's step");
        return false;
    }
    const coop::spill_sync::BloodTally h1 = Lane();
    if (h1.refused_all > h0.refused_all) {
        EndW(RV::Outcome::Fail, "the host's lane refused the intent of the client's step (class, reach, budget or no poo near)");
        return false;
    }
    bool heldOnce = false;
    std::vector<void*> stepMarks;
    OnGameThread([&] {
        heldOnce = AllHere(stepRows);
        stepMarks = NewSince(kPoo, hostDecals);
    });
    if (!heldOnce) {
        EndW(RV::Outcome::Fail, "the host does not hold the splat of the client's step at its place once");
        return false;
    }
    Record(stepMarks);   // the rejoin step carries the client's step too: it is in the host's record, not the host's own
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
    DestroyPooProps();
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
    if (!Arrived(s0, rows.size(), "the host's poo splats", true)) return false;
    bool landed = false;
    OnGameThread([&] { landed = AllHere(rows); LogOff("the client", rows); });
    if (!landed) {
        EndW(RV::Outcome::Fail, "the client does not hold the splat of the host's poo at its place once");
        return false;
    }
    // Its own poo falls and strikes: its splat is a copy's, so the lane removes it.
    const coop::spill_sync::BloodTally t0 = Lane();
    ue_wrap::CachedObjRef poo;
    std::vector<void*> own, before;
    if (!PooFalls(-250.f, 120.f, poo, own, before)) return false;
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
    if (Lane().poo_removed == t0.poo_removed) {
        EndW(RV::Outcome::Invalid, "the client's own poo left no splat for the lane to remove");
        return false;
    }
    UE_LOGI("spill-drill: the splat of the client's own poo was removed");
    Mark("h_own");
    // The game's own poo, made by the host's poo effect at the host: its copy lies here, and the director walks this player to
    // it (the stage puts it beside the poo first when the route is long) and onto it.
    std::string pooText;
    if (!AwaitText("h_poo", pooText, 240) || pooText == "ABORT") return false;
    std::vector<Row> pooRows = ParseRows(pooText);
    if (pooRows.empty()) {
        EndW(RV::Outcome::Invalid, "the host's own poo's place could not be read");
        return false;
    }
    const ue_wrap::FVector pooAt = pooRows.front().at;
    pooRows.erase(pooRows.begin());
    if (!pooRows.empty()) {
        if (!Arrived(s0, rows.size() + pooRows.size(), "the splats of the host's own poo", true)) return false;
        bool splatted = false;
        OnGameThread([&] { splatted = AllHere(pooRows); LogOff("the client", pooRows); });
        if (!splatted) {
            EndW(RV::Outcome::Fail, "the client does not hold the splat the host's own poo left at its place once");
            return false;
        }
    }
    ue_wrap::CachedObjRef copy;
    if (!WaitFor([&] {
            for (const wchar_t* cls : {L"prop_poo_Child_C", L"prop_poo_C"})
                for (void* d : Decals(cls)) {
                    ue_wrap::FVector l{};
                    if (!E::TryGetActorLocation(d, l)) continue;
                    const float dx = l.X - pooAt.X, dy = l.Y - pooAt.Y, dz = l.Z - pooAt.Z;
                    if (dx * dx + dy * dy + dz * dz <= 150.f * 150.f) {
                        copy.Set(d);
                        return true;
                    }
                }
            return false;
        }, 60)) {
        EndW(RV::Outcome::Invalid, "the host's own poo has no copy on the client to step on");
        return false;
    }
    std::vector<void*> stepRows;
    if (!Step(copy, stepRows)) return false;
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
    if (!Arrived(s0, rows.size() + pooRows.size() + rows2.size(), "the host's second poo splats", true)) return false;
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
    const size_t want = rows.size() + pooRows.size() + stepRows.size() + rows2.size();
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
    if (!BodyFalls(origin.X + kHostBodyDx - now.X, origin.Y + kHostBodyDy - now.Y, marks) || marks.empty()) {
        EndW(RV::Outcome::Invalid, "the host's second falling body did not spawn, did not end or left no blood mark");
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
    if (!BodyFalls(ax * kOffCm, ay * kOffCm, body) || body.empty()) {
        why = "the fence's falling body did not spawn, did not end or left no blood mark";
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
    if (!BodyFalls(-300.f, -200.f, marks) || marks.empty()) {
        EndW(RV::Outcome::Invalid, std::string("the host's falling body left no mark ") + when);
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
