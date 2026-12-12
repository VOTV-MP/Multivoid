// coop/dev/build_state_probe_p3a_fix.cpp -- the building-state probe's p6: a client holds a wallfixer at a wall while the
// product's cancel row answers its fix. Logs `p3 p6 ...` lines; measures, judges nothing. The host stages a wall and a
// wallfixer before the client's puppet; the client waits until its copy of the tool is no longer parked by the host's drive (Hold
// Object refuses a body that is not simulating), takes it in hand, writes its `concrete` int (a fresh tool has none), aims the
// camera at the wall with the director's fan and presses the left click by reflection: the tool's own 0.5 s timer then
// calls `fixing`, which calls customWall_C::fix, and every fix PRE says its gap from the one before. The release follows the
// fourth PRE. When the fan cannot aim, `fixing` is called twice 0.5 s of world time apart instead. The same watch says every
// other fix PRE under the act the caller names (p1's by-reflection calls). The tool is a normal wallfixer: the product cancels
// the loop of a cheat one (building_inert), which this part never sets. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "building_state_drill_detail.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_ground.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_key_index.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace DG = coop::dev::drill_ground;
namespace HB = coop::hand_item;
namespace SG = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace AF = coop::director;
namespace BSD = coop::dev::building_state_drill::detail;

UE_FACT_FN(kRowFix, "build_state_probe", L"customWall_C", L"fix", Declared);
constexpr int kFixTag = 0x50334130;   // 'P3A0'

constexpr const wchar_t* kFixerPath = L"/Game/objects/prop_wallfixer.prop_wallfixer_C";
constexpr const char* kStageSig = "p3_stage";    // host to client: "<fixer key> <wall x> <y> <z>", or "none"
constexpr const char* kFixDone = "p3_fix_done";  // client to host: p6 is over

constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this part within this
constexpr uint64_t kPeerBoundMs = 300000;    // the host: the client's p6 ends within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: the tool and the wall stand within this of the host's word
constexpr uint64_t kGatherBoundMs = 90000;   // the client: its copy of the tool is free of the host's drive within this
constexpr uint32_t kStepBoundTicks = 3600;   // a step that waits on the game ends within this
constexpr uint32_t kFixPres = 4;             // the loop's fix PREs read before the release
constexpr float    kFallbackGapS = 0.5f;     // the fallback's stimulus: the tool's own timer period, between two `fixing` calls
constexpr float    kAheadCm = 220.f;         // the wall stands this far ahead of the puppet
constexpr float    kWallBoundCm = 30.f;      // the client's wall copy stands this near the host's

// ---- the fix watch ----

const char* g_act = "fixwatch";
uint32_t    g_pre = 0;
uint64_t    g_prevMs = 0;
float       g_prevWt = -1.f;
bool        g_registered = false, g_settled = false;

int ConcreteOf(void* hand) {
    int32_t c = -1;
    if (hand) ReadIntField(hand, L"concrete", c);
    return c;
}

SG::Verdict OnFixPre(const SG::Call& c) {
    const uint64_t now = coop::net::NowMs();
    float wt = -1.f;
    E::TryGetWorldTimeSeconds(wt);
    Event("p3 %s fix PRE #%u on %s gap=%llu ms worldgap=%.3f s caller=%s ours=%d depth=%d hand concrete=%d", g_act, ++g_pre,
          ClassOrNull(c.object).c_str(), static_cast<unsigned long long>(g_prevMs ? now - g_prevMs : 0),
          static_cast<double>(g_prevWt >= 0.f ? wt - g_prevWt : -1.f),
          c.callerFunction ? Narrow(R::ToString(R::NameOf(c.callerFunction))).c_str() : "native", c.fromOurCode ? 1 : 0,
          c.depth, ConcreteOf(HB::LocalHandActor()));
    g_prevMs = now;
    g_prevWt = wt;
    return SG::Verdict::Run;   // the product's own row cancels on a client; this one only reads
}

// ---- the host's stage ----

ue_wrap::CachedObjRef g_fixer, g_stageWall;
uint32_t g_stageTick = 0;

// ---- the client's loop ----

enum class CS : uint8_t { WaitStage, FindStage, Gather, WaitHand, Aim, Loop, FallbackWait, Report, Over };

struct Client {
    CS       st = CS::WaitStage;
    uint32_t tick = 0;
    uint64_t ms = 0;
    PeerWait wait;
    std::wstring key;
    ue_wrap::FVector wallAt{};
    ue_wrap::CachedObjRef wall, fixer;
    AF::AimFan fan;
    bool     fallback = false;
    float    fbWt = -1.f;
    int      fbCalls = 0;
} g_c;

void CTo(CS s) {
    g_c.st = s;
    g_c.tick = PumpTick();
    g_c.ms = coop::net::NowMs();
}

bool CLate() { return PumpTick() - g_c.tick >= kStepBoundTicks; }

// The part is over: the host is told, and nothing in it runs again.
void End(const char* why) {
    PS::Mark(kFixDone, why);
    CTo(CS::Over);
}

void Abort(const char* why) {
    Unmeasured("p6", "%s", why);
    End("aborted");
}

bool Press(void* hand, void* player, const wchar_t* name) {
    void* fn = FnOf(hand, name);
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"player", player) && ue_wrap::Call(hand, f);
}

// The nearest customWall_C to the host's wall place, within kWallBoundCm.
void* WallNear(const ue_wrap::FVector& at) {
    void* best = nullptr;
    float bd = kWallBoundCm;
    for (void* w : Live(L"customWall_C")) {
        ue_wrap::FVector p{};
        if (E::TryGetActorLocation(w, p) && DG::Dist(p, at) <= bd) {
            bd = DG::Dist(p, at);
            best = w;
        }
    }
    return best;
}

// One step of the fan at the wall's bounds centre; Failed when the wall or the player cannot be read.
AF::AimFan::State AimTick(void* player) {
    void* wall = g_c.wall.Get();
    ue_wrap::FVector origin{}, ext{};
    if (!wall || !player || !E::GetActorBounds(wall, true, origin, ext)) return AF::AimFan::State::Failed;
    return g_c.fan.Tick(player, origin, E::ReadMainPlayerHitActor(player) == wall);
}

void Reading(void* hand, const char* how) {
    Event("p3 p6 %s: %u fix PREs; concrete now %d (written 5 before the press)", how, g_pre, ConcreteOf(hand));
}

}  // namespace

bool P3aWatchFix() {
    if (g_settled) return true;
    if (!g_registered) g_registered = SG::WatchName(kRowFix, kFixTag, &OnFixPre, nullptr);
    if (!g_registered) g_settled = SG::IsInstalled();   // refused for good: said by the gate
    else {
        SG::ResolvePendingNames();
        g_settled = SG::NameWatchLive(kRowFix, kFixTag) || SG::NameWatchSettled(kRowFix, kFixTag);
    }
    if (g_settled) Info("p3 watch customWall_C::fix: %s", SG::NameWatchLive(kRowFix, kFixTag) ? "live" : "dead");
    return g_settled;
}

void P3aFixAct(const char* act) { g_act = act; }

bool P3aFixStage(const ue_wrap::FVector& at, const ue_wrap::FVector& fwd) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kFixerPath);
    void* wall = BSD::MakeWallAt({at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z}, std::atan2(fwd.Y, fwd.X) * 57.29578f + 90.f, BSD::kDrillWallScale);
    void* fixer = cls ? E::SpawnActor(cls, {at.X + fwd.X * 100.f, at.Y + fwd.Y * 100.f, at.Z + 100.f}) : nullptr;
    if (!wall || !fixer) {
        Unmeasured("p6", "the stage's wall or wallfixer did not stand (wall=%d fixer=%d)", wall ? 1 : 0, fixer ? 1 : 0);
        PS::Mark(kStageSig, "none");
        return false;
    }
    g_fixer.Set(fixer);
    g_stageWall.Set(wall);
    g_stageTick = PumpTick();
    Info("p3 p6 stage: wall %s | wallfixer %s", TransformOf(wall).c_str(), TransformOf(fixer).c_str());
    return true;
}

void P3aFixNoStage() { PS::Mark(kStageSig, "none"); }

int P3aFixSend() {
    void* wall = g_stageWall.Get();
    const std::string key = Key(g_fixer.Get());
    ue_wrap::FVector at{};
    if (!wall || !E::TryGetActorLocation(wall, at) || key == "none") {   // the tool's key arrives with its registration
        if (PumpTick() - g_stageTick < kStepBoundTicks) return 0;
        Unmeasured("p6", "the stage's wall or the wallfixer's key never came");
        PS::Mark(kStageSig, "none");
        return -1;
    }
    char buf[96];
    std::snprintf(buf, sizeof(buf), " %.1f %.1f %.1f", static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z));
    PS::Mark(kStageSig, key + buf);
    Info("p3 p6 stage sent: wallfixer key %s", key.c_str());
    return 1;
}

int P3aFixAwait(PeerWait& w) {
    const int r = AwaitPeer(w, "p6", kFixDone, "the client's fix loop", kPeerBoundMs);
    if (r > 0) Info("p3 p6 the client says: %s", w.text.c_str());
    return r;
}

Res P3aFixClient() {
    Client& c = g_c;
    void* player = coop::players::Registry::Get().Local();   // this peer's own player
    void* hand = HB::LocalHandActor();
    switch (c.st) {
    case CS::WaitStage: {
        if (!P3aWatchFix()) return Res::Working;
        const int w = AwaitPeer(c.wait, "p6", kStageSig, "the host's stage", kFirstBoundMs);
        if (w == 0) return Res::Working;
        std::istringstream words(c.wait.text);
        std::string key;
        words >> key >> c.wallAt.X >> c.wallAt.Y >> c.wallAt.Z;
        if (w < 0 || key == "none" || !words) {
            if (w > 0) Unmeasured("p6", "the host made no stage (%s)", c.wait.text.c_str());
            End("no stage");
            return Res::Working;
        }
        c.key = Widen(key);
        CTo(CS::FindStage);
        return Res::Working;
    }
    case CS::FindStage: {
        if (!PollDue(c.wait, coop::net::NowMs())) return Res::Working;
        void* fixer = PK::Find(c.key);
        void* wall = WallNear(c.wallAt);
        if (!fixer || !wall) {
            if (coop::net::NowMs() - c.ms >= kMirrorBoundMs) Abort("the wallfixer or the wall never stood on the client");
            return Res::Working;
        }
        c.wall.Set(wall);
        c.fixer.Set(fixer);
        Label(wall, "cW");
        CTo(CS::Gather);
        return Res::Working;
    }
    case CS::Gather: {   // as the prop drills' AwaitGather: a copy the host's drive still parks has physics off, and Hold Object refuses it
        if (!PollDue(c.wait, coop::net::NowMs())) return Res::Working;
        void* fixer = c.fixer.Get();
        if (!fixer) {
            Abort("the client's wallfixer copy was gone before it could be taken");
            return Res::Working;
        }
        const bool parked = coop::prop_drive_stream::IsParked(fixer), simulating = E::IsActorRootSimulatingPhysics(fixer);
        if (parked || !simulating) {
            if (coop::net::NowMs() - c.ms >= kGatherBoundMs) {
                Event("p3 p6 the wallfixer copy never became gatherable: parked=%d simulating=%d frozen=%d", parked ? 1 : 0,
                      simulating ? 1 : 0, ue_wrap::prop::IsFrozen(fixer) ? 1 : 0);
                Abort("the wallfixer copy stayed parked or without physics");
            }
            return Res::Working;
        }
        bool collected = false;
        if (!player || !E::CallMainPlayerHoldObject(player, fixer, collected)) {
            Abort("Hold Object did not run on the wallfixer");
            return Res::Working;
        }
        Event("p3 p6 Hold Object on the wallfixer after %llu ms: collected=%d (a client's take answers 0 while the host's grant is out)",
              static_cast<unsigned long long>(coop::net::NowMs() - c.ms), collected ? 1 : 0);
        CTo(CS::WaitHand);
        return Res::Working;
    }
    case CS::WaitHand:
        if (!hand || R::ClassNameOf(hand) != L"prop_wallfixer_C" || !HB::OwnAnnounced(L"prop_wallfixer_C")) {
            if (CLate()) Abort("the hand never held a wallfixer the lane announced");
            return Res::Working;
        }
        if (!WriteIntField(hand, L"concrete", 5)) {   // a fresh tool has none; the fix needs some to reach a wall
            Abort("the tool's concrete int could not be written");
            return Res::Working;
        }
        Event("p3 p6 hand holds the wallfixer: concrete=%d, wall %s %s", ConcreteOf(hand), TransformOf(c.wall.Get()).c_str(),
              Health(c.wall.Get()).c_str());
        c.fan = AF::AimFan();
        g_act = "p6";
        CTo(CS::Aim);
        return Res::Working;
    case CS::Aim: {
        const AF::AimFan::State st = AimTick(player);
        if (st == AF::AimFan::State::Working && !CLate()) return Res::Working;
        c.fallback = st != AF::AimFan::State::Aimed;
        g_pre = 0;
        g_prevMs = 0;
        g_prevWt = -1.f;
        ue_wrap::FVector at{};
        if (c.fallback) {   // the camera never named the wall: the hit is written, the press calls `fixing` once
            void* hit = player ? E::ReadMainPlayerHitActor(player) : nullptr;
            Info("p3 p6 the fan never aimed the camera at the wall (the trace names %s): fixing is called by reflection",
                 hit ? ClassOrNull(hit).c_str() : "nothing");
            void* wall = c.wall.Get();
            if (!wall || !player || !E::TryGetActorLocation(wall, at) || !E::WriteMainPlayerHitResult(player, wall, nullptr, at)) {
                Abort("the hit could not be written");
                return Res::Working;
            }
        }
        if (!hand || !Press(hand, player, L"playerHandUse_LMB")) {
            Abort("playerHandUse_LMB did not run on the wallfixer");
            return Res::Working;
        }
        Event("p3 p6 LMB pressed (%s); concrete=%d", c.fallback ? "fallback: the hit written" : "the camera aimed at the wall", ConcreteOf(hand));
        if (c.fallback) {
            Press(hand, player, L"playerHandRelease_LMB");   // the press started the 0.5 s timer: stopped, the calls are ours
            E::TryGetWorldTimeSeconds(c.fbWt);
            c.fbCalls = 1;
        }
        CTo(c.fallback ? CS::FallbackWait : CS::Loop);
        return Res::Working;
    }
    case CS::Loop:   // the tool's own timer drives the PREs: the fan holds the camera until enough have come
        AimTick(player);
        if (g_pre < kFixPres && !CLate()) return Res::Working;
        if (hand) Press(hand, player, L"playerHandRelease_LMB");
        if (g_pre < kFixPres) {
            Reading(hand, "bound ran out");
            Abort("the loop gave fewer fix PREs than asked within the bound");
        } else {
            CTo(CS::Report);
        }
        return Res::Working;
    case CS::FallbackWait: {   // `fixing` is called again 0.5 s of world time after the first, as the timer would
        float wt = -1.f;
        E::TryGetWorldTimeSeconds(wt);
        if (c.fbCalls < 2 && wt >= c.fbWt + kFallbackGapS) {
            void* fn = hand ? FnOf(hand, L"fixing") : nullptr;
            ue_wrap::ParamFrame f(fn);
            if (!fn || !f.valid() || !ue_wrap::Call(hand, f)) {
                Abort("fixing did not run by reflection");
                return Res::Working;
            }
            ++c.fbCalls;
        } else if (c.fbCalls >= 2 || CLate()) {
            CTo(CS::Report);
        }
        return Res::Working;
    }
    case CS::Report:
        Reading(hand, c.fallback ? "fallback (two fixing calls)" : "the tool's own loop");
        End(c.fallback ? "fallback" : "done");
        return Res::Working;
    default:
        return Res::Done;
    }
}

void ResetP3aFix() {
    g_c = Client{};
    g_fixer.Reset();
    g_stageWall.Reset();
    g_stageTick = 0;
    g_pre = 0;
    g_prevMs = 0;
    g_prevWt = -1.f;
    g_act = "fixwatch";
}

}  // namespace coop::dev::build_state_probe::detail
