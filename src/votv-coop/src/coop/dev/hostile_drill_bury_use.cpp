// coop/dev/hostile_drill_bury_use.cpp -- see coop/dev/hostile_drill_bury_use.h.

#include "hostile_drill_bury_use.h"

#include "coop/dev/bury_drill_use.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_hole_host.h"
#include "coop/world/bury/bury_use_client.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::hostile_drill::bury_use {
namespace {

namespace N   = coop::net;
namespace E   = ue_wrap::engine;
namespace DR  = coop::director;
namespace HC  = coop::hand_carry;
namespace BHC = coop::bury_hole_client;
namespace BUC = coop::bury_use_client;
namespace SR  = ue_wrap::save_record;
namespace GP  = ue_wrap::growing_plant;

constexpr uint64_t kBoundMs = 300000;        // a bound only says INCONCLUSIVE
constexpr uint64_t kLegSpacingMs = 450;      // between one answer and the next ask: under the host's answer budget (4 a second, burst 2)
constexpr uint64_t kStageEveryMs = 1000;    // the host tries to stage a hole at most this often
constexpr int kStageTries = 20;              // the tries per hole; past them the arm says INCONCLUSIVE
constexpr float kWalkReachCm = 70.f;
constexpr int kWalkDeadlineS = 300;
constexpr uint32_t kNoHoleId = 0x00FFFFFFu;  // a hole id the host never gave (ids count up from 1)
constexpr uint32_t kNoBallEid = 0x00FFFFF0u; // a prop eid the host never gave
constexpr const wchar_t* kPlushPath = L"/Game/objects/prop_eriePlush.prop_eriePlush_C";
// Names a list_farmPlants row might carry, the first the client's table holds is the plant leg's.
constexpr const wchar_t* kPlantRows[] = {L"carrot", L"tomato", L"potato", L"onion", L"pepper", L"corn", L"wheat", L"cabbage"};

enum class Step { WaitReady, WaitHoles, Stand, Hand, Far, Dead, Class, Erie, Plant, FillDead, Done };

struct Hole {
    uint32_t id = 0;
    ue_wrap::CachedObjRef actor;
};

Step g_step = Step::WaitReady;
bool g_hooked = false, g_handTaken = false, g_asked = false, g_hostStaged[2] = {false, false}, g_plushLoaded = false;
uint64_t g_stepMs = 0, g_answerMs = 0, g_stageMs = 0;
int g_stageTries = 0;
bool g_hostGaveUp = false;
uint32_t g_nearId = 0, g_farId = 0, g_expect = 0;
uint8_t g_expectReason = 0;
std::vector<Hole> g_holes;
std::shared_ptr<DR::BackgroundWalk> g_walk;
SR::SaveRecord g_record;   // the brick's, as the lane captures it; each leg forges from it

void CancelWalk() {
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

// The family's verdict form (hostile_drill.cpp, Fail): FAIL and INCONCLUSIVE at WARN with a colon, PASS with " -- " at INFO.
void Done(const char* marker, const char* why) {
    if (std::strcmp(marker, "PASS") == 0) UE_LOGI("[HOSTILE-DRILL] bury_use PASS -- %s", why);
    else UE_LOGW("[HOSTILE-DRILL] bury_use %s: %s", marker, why);
    CancelWalk();
    g_step = Step::Done;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = N::NowMs();
    g_asked = false;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void OnBorn(uint32_t id, void* actor) {
    if (g_holes.size() >= 8) return;
    Hole h;
    h.id = id;
    h.actor.Set(actor);
    g_holes.push_back(h);
}

// The host's answer to one of this client's forged asks: the leg it ends is judged at once.
void OnAnswer(uint32_t requestId, bool consumed, uint8_t reason) {
    if (g_step == Step::Done || g_expect == 0 || requestId != g_expect) return;
    if (consumed) return Done("FAIL", "the host ran the hole's verb and took the item for an ask that must be refused");
    if (reason != g_expectReason) {
        char why[160];
        std::snprintf(why, sizeof(why), "the host refused request %u for reason %u, the leg needs %u", requestId, static_cast<unsigned>(reason),
                      static_cast<unsigned>(g_expectReason));
        return Done("FAIL", why);
    }
    g_expect = 0;
    g_answerMs = N::NowMs();
    switch (g_step) {
    case Step::Far: return Go(Step::Dead);
    case Step::Dead: return Go(Step::Class);
    case Step::Class: return Go(Step::Erie);
    case Step::Erie: return Go(Step::Plant);
    case Step::Plant: return Go(Step::FillDead);
    case Step::FillDead:
        return Done("PASS", "a far hole, a dead hole id, a class that is not the hand's, an erie plush, a plant row and a dead ball were each refused "
                            "for their own reason");
    default: return;
    }
}

// The leg's forged ask: it carries the record the leg names, to the hole the leg names; the expected answer's request id is kept.
void Ask(uint32_t holeId, const SR::SaveRecord& rec, uint8_t reason) {
    g_asked = true;
    g_expectReason = reason;
    g_expect = BUC::SendUse(holeId, rec);
    if (g_expect == 0) Done("INCONCLUSIVE", "an ask was not sent");
}

bool PickHoles(void* me) {
    ue_wrap::FVector mine{};
    if (!E::TryGetActorLocation(me, mine)) return false;
    float best = 0.f, worst = 0.f;
    const Hole* nearH = nullptr;
    const Hole* farH = nullptr;
    for (const Hole& h : g_holes) {
        ue_wrap::FVector at{};
        void* const actor = h.actor.Get();
        if (!actor || !E::TryGetActorLocation(actor, at)) continue;
        const float d = Dist(mine, at);
        if (!nearH || d < best) { best = d; nearH = &h; }
        if (!farH || d > worst) { worst = d; farH = &h; }
    }
    if (!nearH || !farH || nearH == farH) return false;   // both holes are not told yet
    g_nearId = nearH->id;
    g_farId = farH->id;
    ue_wrap::FVector at{};
    E::TryGetActorLocation(nearH->actor.Get(), at);
    g_walk = DR::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS, false, nearH->actor.Get());   // walked up to, never deleted
    UE_LOGI("[HOSTILE-DRILL] bury_use walking to the near hole %u (%.0f cm away); the far hole %u is %.0f cm away", g_nearId, static_cast<double>(best),
            g_farId, static_cast<double>(worst));
    return true;
}

}  // namespace

void TickHost(coop::net::Session& s) {
    if (g_hostGaveUp || !coop::bury_hole_host::WatchLive() || !s.IsSlotWorldReady(1)) return;
    // The client's legs begin when the host's holes are told it, so the host stages them only once what its judge reads is in place: the
    // erie plush's class (a fresh world holds none, so it is loaded here) and the farm table (which reads once the world is up).
    if (!g_plushLoaded) {
        g_plushLoaded = ue_wrap::asset_load::LoadObjectByPath(kPlushPath) != nullptr;
        return;
    }
    if (!ue_wrap::object_index::ClassByName(L"prop_eriePlush_C") || !GP::FarmRowsReadable()) return;
    if (g_hostStaged[0] && g_hostStaged[1]) return;
    const uint64_t now = N::NowMs();
    if (now - g_stageMs < kStageEveryMs) return;   // a failed stage is up to 72 line traces: at most one try a second
    g_stageMs = now;
    if (++g_stageTries > kStageTries) {
        g_hostGaveUp = true;
        return Done("INCONCLUSIVE", "the host found no ground its dig takes for the arm's holes within its tries");
    }
    if (!g_hostStaged[0]) {
        g_hostStaged[0] = coop::dev::bury_drill_use::StageHole({300.f, 400.f});
        if (g_hostStaged[0]) g_stageTries = 0;   // the bound is per hole
    } else {
        g_hostStaged[1] = coop::dev::bury_drill_use::StageHole({3000.f, 2400.f, 1800.f});
    }
}

void TickClient(coop::net::Session*) {
    if (g_step == Step::Done) return;
    if (!g_hooked) {
        g_hooked = true;
        BHC::SetBornHook(&OnBorn);
        BUC::SetAnswerHook(&OnAnswer);
    }
    void* const me = coop::players::Registry::Get().Local();
    const uint64_t now = N::NowMs();
    if (g_step == Step::WaitReady) {
        if (!me || !BHC::DrainApplied() || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(Step::WaitHoles);
    }
    if (now - g_stepMs > kBoundMs) return Done("INCONCLUSIVE", "a step ended on no answer within its bound");
    if (!me) return;
    switch (g_step) {
    case Step::WaitHoles:
        if (PickHoles(me)) Go(Step::Stand);
        return;
    case Step::Stand: {
        const int st = g_walk ? g_walk->state.load() : 2;
        if (st == 0) return;
        g_walk.reset();
        if (st != 1) return Done("INCONCLUSIVE", "the director's walk to the near hole failed or ran out of its deadline");
        return Go(Step::Hand);
    }
    case Step::Hand: {
        if (!g_handTaken) {
            g_handTaken = true;
            if (!coop::dev::drill_hand::TakeIntoHandNow(L"brick", L"prop_C")) Done("INCONCLUSIVE", "a brick did not come into the hand");
            return;
        }
        void* const held = HC::LocalHeld();
        if (!coop::hand_item::OwnAnnounced(L"prop_C") || !held) return;   // the hold goes to the host ahead of the ask
        std::optional<HC::Capture> cap = HC::CaptureHeld(held);
        if (!cap) return Done("INCONCLUSIVE", "the held brick has no record the lane would send");
        g_record = cap->record;
        return Go(Step::Far);
    }
    default: break;
    }
    // A leg's ask goes when the last answer is spaced: the host answers a few a second.
    if (g_asked || now - g_answerMs < kLegSpacingMs) return;
    SR::SaveRecord rec = g_record;
    switch (g_step) {
    case Step::Far: return Ask(g_farId, rec, N::bury_reason::kFar);
    case Step::Dead: return Ask(kNoHoleId, rec, N::bury_reason::kDead);
    case Step::Class:
        rec.className = L"prop_shovel_C";   // the hand holds the brick
        return Ask(g_nearId, rec, N::bury_reason::kHand);
    case Step::Erie:
        rec.className = L"prop_eriePlush_C";
        return Ask(g_nearId, rec, N::bury_reason::kErie);
    case Step::Plant: {
        if (!GP::FarmRowsReadable()) return;   // the table reads once the world is up
        const wchar_t* row = nullptr;
        for (const wchar_t* candidate : kPlantRows)
            if (!row && GP::IsFarmRow(candidate)) row = candidate;
        if (!row) return Done("INCONCLUSIVE", "none of the candidate names is a list_farmPlants row on this client");
        if (rec.names.empty() || rec.names[0].empty()) return Done("INCONCLUSIVE", "the brick's record carries no name to forge");
        rec.names[0][0] = row;
        return Ask(g_nearId, rec, N::bury_reason::kPlant);
    }
    case Step::FillDead:
        g_asked = true;
        g_expectReason = N::bury_reason::kDead;
        g_expect = BUC::SendFill(g_nearId, kNoBallEid);
        if (g_expect == 0) Done("INCONCLUSIVE", "the fill was not sent");
        return;
    default: return;
    }
}

void OnDisconnect() {
    CancelWalk();
    g_step = Step::WaitReady;
    g_hooked = g_handTaken = g_asked = g_plushLoaded = false;
    g_hostStaged[0] = g_hostStaged[1] = false;
    g_stepMs = g_answerMs = g_stageMs = 0;
    g_stageTries = 0;
    g_hostGaveUp = false;
    g_nearId = g_farId = g_expect = 0;
    g_expectReason = 0;
    g_holes.clear();
    g_record = SR::SaveRecord{};
}

}  // namespace coop::dev::hostile_drill::bury_use
