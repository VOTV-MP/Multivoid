// coop/dev/building_state_drill_host.cpp -- the building state drill's host legs: each act, the wait for the lane to have
// sent it, and the mark behind it; see coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "coop/building/building_birth.h"
#include "coop/dev/building_state_drill.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/custom_wall.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::building_state_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CW = ue_wrap::custom_wall;
namespace BS = coop::building_state;
namespace BB = coop::building_birth;
namespace N  = coop::net;
using coop::rig_verdict::Outcome;

constexpr const wchar_t* kUnfinishedPath = L"/Game/objects/customWall_unfinished.customWall_unfinished_C";
constexpr const wchar_t* kPosterPath = L"/Game/objects/poster_c.poster_c_C";
constexpr float kAheadCm = 350.f;  // the first lane is this far ahead of the host's player
constexpr float kLiftCm = 150.f;   // and this far above its feet, so a piece stands in air
constexpr float kLaneCm = 250.f;   // each lane is this far to the side of the one before
constexpr float kDamage = 40.f;    // the damage the host's wall takes: a share of its health, never its death
constexpr uint64_t kPeerBoundMs = 420000;  // a bound says INVALID, never a verdict
constexpr uint64_t kPollMs = 250;
constexpr int kClients = 2;

enum class Phase : uint8_t { WaitClients, H1Sent, H1Ok, H2Sent, H2Ok, H3Sent, H3Ok, H5Sent, H5Ok, H7Staged, H7Told, H7Sent, H7Ok,
                             H8Staged, H8Told,
                             H6Capture, H6Sent, H6Ready, H6Ok };

Phase    g_phase = Phase::WaitClients;
uint64_t g_phaseMs = 0;
uint64_t g_polledMs = 0;
int      g_captureSlot = 0;  // the slot whose world the join-window wall is staged after

// The pieces the legs act on, held by slot and serial, and the id each got when the drain enrolled it.
ue_wrap::CachedObjRef g_unfinished, g_wall, g_poster, g_joinWall, g_swapUnfinished, g_swapWall;
uint32_t     g_unfinishedEid = 0, g_wallEid = 0, g_posterEid = 0, g_joinEid = 0, g_swapUnfinishedEid = 0, g_swapWallEid = 0;
std::wstring g_wallKey;  // the wall the host destroys: its key, for the mark that says it is gone

void Enter(Phase p) {
    g_phase = p;
    g_phaseMs = coop::net::NowMs();
    ForgetSends();
}

bool Bounded(uint64_t now, const char* what) {
    if (now - g_phaseMs < kPeerBoundMs) return false;
    End(Outcome::Invalid, "%s within %llu s", what, static_cast<unsigned long long>(kPeerBoundMs / 1000));
    return true;
}

// Both clients have posted `base`-<their slot>.
bool ClientsSaid(const char* base) {
    std::string text;
    const int clients = IsPosterArm() ? 1 : kClients;
    for (int slot = 1; slot <= clients; ++slot) {
        const std::string name = std::string(base) + "-" + std::to_string(slot);
        if (!PS::Peek(name.c_str(), text)) return false;
    }
    return true;
}

// The place the next piece stands: ahead of the host's own player, `lane` to its side.
bool Spot(int lane, ue_wrap::FVector& at) {
    void* const player = coop::players::Registry::Get().Local();
    ue_wrap::FVector here;
    if (!player || !E::TryGetActorLocation(player, here)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(player);
    const float side = static_cast<float>(lane) * kLaneCm;
    at = {here.X + fwd.X * kAheadCm - fwd.Y * side, here.Y + fwd.Y * kAheadCm + fwd.X * side, here.Z + kLiftCm};
    return true;
}

bool WriteInt(void* obj, const wchar_t* name, int32_t value) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &value, sizeof(value));
    return true;
}

// An unfinished wall as the wallbuilder's addWall spawns it, at a place and turned a yaw in degrees: the tool's scale,
// with shape and material written between the begin and the finish.
void* SpawnUnfinishedAt(const ue_wrap::FVector& at, float yaw) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kUnfinishedPath);
    if (!cls) return nullptr;
    const ue_wrap::FVector scale{2.f, 0.2f, 1.f};
    const ue_wrap::FRotator rot{0.f, yaw, 0.f};
    void* const w = E::BeginDeferredSpawn(cls, at, rot, 1, &scale);
    if (!w) return nullptr;
    WriteInt(w, L"shape", 0);
    WriteInt(w, L"material", -1);
    return E::FinishDeferredSpawn(w, at, rot, &scale) ? w : nullptr;
}

void* SpawnUnfinished(int lane) {
    ue_wrap::FVector at;
    return Spot(lane, at) ? SpawnUnfinishedAt(at, 37.f) : nullptr;
}

// The wall an unfinished wall becomes by its buildWall (the cheat path): the spawn it makes is the one recorded at the finish.
void* BuildWall(void* unfinished) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(unfinished), L"buildWall");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<bool>(L"isCheat", true)) return nullptr;
    coop::host_spawn_watcher::dev::CaptureBirths(true);
    const bool ran = ue_wrap::Call(unfinished, f);
    coop::host_spawn_watcher::dev::CaptureBirths(false);
    if (!ran) return nullptr;
    for (const ue_wrap::CachedObjRef& born : coop::host_spawn_watcher::dev::CapturedBirths()) {
        void* const a = born.Get();
        if (a && R::ClassNameOf(a) == L"customWall_C") return a;
    }
    return nullptr;
}

void* MakeWall(int lane) {
    void* const u = SpawnUnfinished(lane);
    return u ? BuildWall(u) : nullptr;
}

bool Damage(void* wall) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(wall), L"damage");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<float>(L"damage", kDamage) && ue_wrap::Call(wall, f);
}

void* SpawnPoster(int lane) {
    ue_wrap::FVector at;
    // The class the level's own posters and the poster item put (poster_C, which the engine reads back as "poster_c"),
    // not the poster_c_C subclass: the host's own birth of that spelling was once refused as outside the family.
    const std::vector<void*> level = R::FindObjectsByClass(L"poster_C");
    void* const cls = level.empty() ? ue_wrap::asset_load::LoadObjectByPath(kPosterPath) : R::ClassOf(level.front());
    if (!cls || !Spot(lane, at)) return nullptr;
    const ue_wrap::FVector scale{1.f, 1.f, 1.f};
    const ue_wrap::FRotator rot{0.f, 90.f, 0.f};
    void* const p = E::BeginDeferredSpawn(cls, at, rot, 1, &scale);
    return p && E::FinishDeferredSpawn(p, at, rot, &scale) ? p : nullptr;
}

// The mark that says `actor` stands as it does now (health and crack -1 where the piece has none to read). Crack
// is judged only at the steps after a damage: an undamaged wall's crack is the game's own look, the material's
// default on a wall the host built and health/maxHealth on a copy that ran loadData (SHEET-P2.3a F-b), so the two
// differ in single player too; its health says its state.
BS::Mark MarkOf(uint8_t step, void* actor) {
    BS::Mark m;
    m.step = step;
    m.present = true;
    m.key = ue_wrap::prop::GetInteractableKeyString(actor);
    Pose pose;
    if (ReadPose(actor, pose)) {
        m.loc[0] = pose.loc.X;
        m.loc[1] = pose.loc.Y;
        m.loc[2] = pose.loc.Z;
        m.yaw = pose.yaw;
        m.scale[0] = pose.scale.X;
        m.scale[1] = pose.scale.Y;
        m.scale[2] = pose.scale.Z;
    }
    float v = 0.f;
    m.health = CW::ReadHealth(actor, v) ? v : -1.f;
    const bool damaged = step == kStepDamaged || step == kStepJoinWall;
    m.crack = damaged && CW::ReadCrack(actor, v) ? v : -1.f;
    return m;
}

bool SayMark(uint32_t eid, const BS::Mark& m) {
    if (BB::dev::SendMark(eid, m)) return true;
    End(Outcome::Invalid, "the mark of step %u for eid=%u could not be sent", static_cast<unsigned>(m.step), eid);
    return false;
}

void StageH1() {
    void* const u = SpawnUnfinished(0);
    void* const w = MakeWall(1);
    if (!u || !w) {
        End(Outcome::Invalid, "h1: the host could not build an unfinished wall and a wall (unfinished=%d wall=%d)", u ? 1 : 0,
            w ? 1 : 0);
        return;
    }
    g_unfinished.Set(u);
    g_wall.Set(w);
    UE_LOGI("building-state: h1 staged an unfinished wall and a wall");
    Enter(Phase::H1Sent);
}

void StageH2() {
    void* const w = g_wall.Get();
    if (!w || !Damage(w)) {
        End(Outcome::Invalid, "h2: the host could not damage its wall");
        return;
    }
    UE_LOGI("building-state: h2 damaged the wall");
    Enter(Phase::H2Sent);
}

// The poster arm proves the family check only if the engine spells the level's poster class otherwise than poster_C.
bool PosterArmCanTell() {
    const std::vector<void*> level = R::FindObjectsByClass(L"poster_C");
    const std::wstring name = level.empty() ? std::wstring() : R::ClassNameOf(level.front());
    if (name.empty() || name == L"poster_C") {
        End(Outcome::Invalid, "h3: %s, so the poster arm cannot tell a case-blind family check from a strict one",
            name.empty() ? "the level holds no poster_C" : "the engine spells the level's poster class poster_C");
        return false;
    }
    UE_LOGI("building-state: h3 the level's poster class reads back as '%ls'", name.c_str());
    return true;
}

void StageH3() {
    if (IsPosterArm() && !PosterArmCanTell()) return;
    void* const p = SpawnPoster(0);
    if (!p) {
        End(Outcome::Invalid, "h3: the host could not place a poster");
        return;
    }
    g_poster.Set(p);
    UE_LOGI("building-state: h3 placed a poster");
    Enter(Phase::H3Sent);
}

void StageH5() {
    void* const w = g_wall.Get();
    if (w) g_wallKey = ue_wrap::prop::GetInteractableKeyString(w);
    if (!w || !E::DestroyActor(w)) {
        End(Outcome::Invalid, "h5: the host could not destroy its wall");
        return;
    }
    UE_LOGI("building-state: h5 destroyed the wall");
    Enter(Phase::H5Sent);
}

// h7, first half: an unfinished wall nothing has built from yet, so the clients can confirm they hold it.
void StageH7Unfinished() {
    void* const u = SpawnUnfinished(2);
    if (!u) {
        End(Outcome::Invalid, "h7: the host could not build an unfinished wall");
        return;
    }
    g_swapUnfinished.Set(u);
    UE_LOGI("building-state: h7 staged an unfinished wall");
    Enter(Phase::H7Staged);
}

// h7, second half: the wall that unfinished wall becomes by its buildWall, the replacement the game makes in play.
void StageH7Build() {
    void* const u = g_swapUnfinished.Get();
    void* const w = u ? BuildWall(u) : nullptr;
    if (!w) {
        End(Outcome::Invalid, "h7: the host could not build a wall from its unfinished wall (unfinished=%d)", u ? 1 : 0);
        return;
    }
    g_swapWall.Set(w);
    UE_LOGI("building-state: h7 built a wall from the unfinished wall");
    Enter(Phase::H7Sent);
}

// h8: one of each tool a client builds with, standing for the first client to call (building_state_drill_h8.cpp), in the
// order its stage line names them.
constexpr const wchar_t* kToolPaths[] = {
    L"/Game/objects/prop_wallfixer.prop_wallfixer_C", L"/Game/objects/prop_wallbuilder.prop_wallbuilder_C",
    L"/Game/objects/prop_poster.prop_poster_C", L"/Game/objects/prop_nail.prop_nail_C"};
constexpr int kToolCount = 4;
ue_wrap::CachedObjRef g_tools[kToolCount];

void StageH8() {
    for (int i = 0; i < kToolCount; ++i) {
        ue_wrap::FVector at;
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kToolPaths[i]);
        void* const tool = cls && Spot(4 + i, at) ? E::SpawnActor(cls, at) : nullptr;
        if (!tool) {
            End(Outcome::Invalid, "h8: the host could not stand the tool %s", Narrow(kToolPaths[i]).c_str());
            return;
        }
        g_tools[i].Set(tool);
    }
    UE_LOGI("building-state: h8 staged the build tools");
    Enter(Phase::H8Staged);
}

// The tools' keys, once every one has registered, told to the first client.
bool SayH8Stage() {
    std::string line;
    for (int i = 0; i < kToolCount; ++i) {
        void* const tool = g_tools[i].Get();
        const std::wstring key = tool ? ue_wrap::prop::GetInteractableKeyString(tool) : std::wstring();
        if (!tool) {
            End(Outcome::Invalid, "h8: a staged tool is gone before the first client could call it");
            return false;
        }
        if (key.empty() || key == L"None" || key.find(L' ') != std::wstring::npos) return false;
        line += (line.empty() ? "" : " ") + Narrow(key);
    }
    PS::Mark("bsd-h8-stage", line);
    return true;
}

// A mark for a piece that survives into the rejoined world; INVALID when the host no longer holds it.
bool SayPiece(uint8_t step, uint32_t eid, const ue_wrap::CachedObjRef& ref, const char* what) {
    void* const actor = ref.Get();
    if (!actor) {
        End(Outcome::Invalid, "h6: the host's %s is gone before its mark", what);
        return false;
    }
    return SayMark(eid, MarkOf(step, actor));
}

}  // namespace

// The nail steps' wall, for n8: built the way h1 builds one, at a place of the caller's and turned a yaw in degrees.
void* MakeWallAt(const ue_wrap::FVector& at, float yaw) {
    void* const u = SpawnUnfinishedAt(at, yaw);
    return u ? BuildWall(u) : nullptr;
}

void HostTick(coop::net::Session& session) {
    const uint64_t now = coop::net::NowMs();
    if (g_phaseMs == 0) g_phaseMs = now;
    if (now - g_polledMs < kPollMs) return;
    g_polledMs = now;
    WatchSends();
    switch (g_phase) {
    case Phase::WaitClients:
        // The poster arm has one client and the host's poster alone.
        if (!session.IsSlotWorldReady(1) || (!IsPosterArm() && !session.IsSlotWorldReady(2)) ||
            !ClientsSaid("bsd-ready")) {
            Bounded(now, "no word that both clients' replays settled");
            return;
        }
        if (IsPosterArm()) StageH3();
        else StageH1();
        return;
    case Phase::H1Sent:
        g_unfinishedEid = EidOf(g_unfinished.Get());
        g_wallEid = EidOf(g_wall.Get());
        if (!g_unfinishedEid || !g_wallEid || !HasSent(N::kBuildingStateBirth, g_unfinishedEid) ||
            !HasSent(N::kBuildingStateBirth, g_wallEid)) {
            Bounded(now, "h1: the lane sent no birth of the host's pieces");
            return;
        }
        if (SayMark(g_unfinishedEid, MarkOf(kStepUnfinished, g_unfinished.Get())) &&
            SayMark(g_wallEid, MarkOf(kStepWall, g_wall.Get())))
            Enter(Phase::H1Ok);
        return;
    case Phase::H1Ok:
        if (ClientsSaid("bsd-ok2")) StageH2();
        else Bounded(now, "h1: no word of both clients judging the marks");
        return;
    case Phase::H2Sent:
        if (!HasSent(N::kBuildingStateState, g_wallEid)) {
            Bounded(now, "h2: the lane sent no state of the damaged wall");
            return;
        }
        if (SayMark(g_wallEid, MarkOf(kStepDamaged, g_wall.Get()))) Enter(Phase::H2Ok);
        return;
    case Phase::H2Ok:
        if (ClientsSaid("bsd-ok3")) StageH3();
        else Bounded(now, "h2: no word of both clients judging the mark");
        return;
    case Phase::H3Sent:
        g_posterEid = EidOf(g_poster.Get());
        if (IsPosterArm() && g_posterEid && WasRefused(N::kBuildingStateBirth, g_posterEid)) {
            End(Outcome::Fail, "h3: the host did not write the birth of its poster eid=%u, so no client hears of it", g_posterEid);
            return;
        }
        if (!g_posterEid || !HasSent(N::kBuildingStateBirth, g_posterEid)) {
            Bounded(now, "h3: the lane sent no birth of the poster");
            return;
        }
        if (SayMark(g_posterEid, MarkOf(kStepPoster, g_poster.Get()))) Enter(Phase::H3Ok);
        return;
    case Phase::H3Ok:
        if (ClientsSaid("bsd-ok4") && IsPosterArm())
            End(Outcome::Pass, "a poster the host placed, of the class the level's posters have, reached the client and stands");
        else if (ClientsSaid("bsd-ok4")) StageH5();
        else Bounded(now, "h3: no word of both clients judging the mark and their own damage call");
        return;
    case Phase::H5Sent: {
        if (!HasSent(N::kBuildingStateDestroy, g_wallEid)) {
            Bounded(now, "h5: the lane sent no destroy of the wall");
            return;
        }
        BS::Mark gone;
        gone.step = kStepGone;
        gone.present = false;
        gone.key = g_wallKey;
        if (SayMark(g_wallEid, gone)) Enter(Phase::H5Ok);
        return;
    }
    case Phase::H5Ok:
        if (ClientsSaid("bsd-ok5")) StageH7Unfinished();
        else Bounded(now, "h5: no word of both clients judging the mark");
        return;
    case Phase::H7Staged:
        g_swapUnfinishedEid = EidOf(g_swapUnfinished.Get());
        if (!g_swapUnfinishedEid || !HasSent(N::kBuildingStateBirth, g_swapUnfinishedEid)) {
            Bounded(now, "h7: the lane sent no birth of the unfinished wall");
            return;
        }
        if (SayMark(g_swapUnfinishedEid, MarkOf(kStepSwapUnfinished, g_swapUnfinished.Get()))) Enter(Phase::H7Told);
        return;
    case Phase::H7Told:
        if (ClientsSaid("bsd-ok6")) StageH7Build();
        else Bounded(now, "h7: no word of both clients confirming the unfinished wall");
        return;
    case Phase::H7Sent: {
        void* const wall = g_swapWall.Get();
        if (!wall) {
            End(Outcome::Invalid, "h7: the host's built wall is gone before its mark");
            return;
        }
        g_swapWallEid = EidOf(wall);
        if (!g_swapWallEid || !HasSent(N::kBuildingStateBirth, g_swapWallEid) ||
            !HasSent(N::kBuildingStateDestroy, g_swapUnfinishedEid)) {
            Bounded(now, "h7: the lane sent no destroy of the unfinished wall and birth of the wall");
            return;
        }
        if (SayMark(g_swapWallEid, MarkOf(kStepSwapWall, wall))) Enter(Phase::H7Ok);
        return;
    }
    case Phase::H7Ok:
        if (ClientsSaid("bsd-ok7")) StageH8();
        else Bounded(now, "h7: no word of both clients judging the mark");
        return;
    case Phase::H8Staged:
        if (SayH8Stage()) Enter(Phase::H8Told);
        else if (!Done()) Bounded(now, "h8: a staged tool never got its key");
        return;
    case Phase::H8Told: {
        std::string text;
        if (!PS::Peek("bsd-ok8-1", text)) {
            Bounded(now, "h8: no word of the first client judging the build tools");
            return;
        }
        void* const wall = g_swapWall.Get();
        if (!wall) {
            End(Outcome::Invalid, "h8: the host's built wall is gone before the first life's end");
            return;
        }
        // The first life is over only now: the rejoin follows this mark, so the world cut comes after h8's verdict.
        if (SayMark(g_swapWallEid, MarkOf(kStepLife1Done, wall))) {
            Enter(Phase::H6Capture);
            UE_LOGI("building-state: h1-h8 judged; waiting for the rejoined client's world cut");
        }
        return;
    }
    case Phase::H6Capture: Bounded(now, "h6: no world cut of a rejoining client"); return;
    case Phase::H6Sent:
        g_joinEid = EidOf(g_joinWall.Get());
        if (!g_joinEid || !HasSent(N::kBuildingStateState, g_joinEid)) {
            Bounded(now, "h6: the lane sent no state of the join-window wall");
            return;
        }
        Enter(Phase::H6Ready);
        return;
    case Phase::H6Ready:
        if (!session.IsSlotWorldReady(g_captureSlot)) {
            Bounded(now, "h6: the rejoining client was never ready");
            return;
        }
        // Each piece that survived the first life, then the join-window wall last: the rejoined client judges them in this order.
        if (SayPiece(kStepJoinUnfinished, g_unfinishedEid, g_unfinished, "unfinished wall") &&
            SayPiece(kStepJoinPoster, g_posterEid, g_poster, "poster") &&
            SayPiece(kStepJoinSwapWall, g_swapWallEid, g_swapWall, "wall built from an unfinished one") &&
            SayPiece(kStepJoinWall, g_joinEid, g_joinWall, "join-window wall"))
            Enter(Phase::H6Ok);
        return;
    case Phase::H6Ok: {
        std::string text;
        if (PS::Peek("bsd-h6-ok", text)) {
            End(Outcome::Pass, "the host's walls and posters are born, changed and removed on every client, a client cannot "
                               "change one, and a join-window wall arrives once with its health and crack");
            return;
        }
        Bounded(now, "h6: no word of the rejoined client judging the mark");
        return;
    }
    }
}

void HostNoteCaptured(int slot) {
    if (g_phase != Phase::H6Capture) return;  // the cuts of the first joins are not the rejoin's
    void* const w = MakeWall(0);
    if (!w || !Damage(w)) {
        End(Outcome::Invalid, "h6: the host could not build and damage a wall after slot %d's world cut", slot);
        return;
    }
    g_joinWall.Set(w);
    g_captureSlot = slot;
    UE_LOGI("building-state: h6 staged a damaged wall after slot %d's world cut", slot);
    Enter(Phase::H6Sent);
}

}  // namespace coop::dev::building_state_drill::detail
