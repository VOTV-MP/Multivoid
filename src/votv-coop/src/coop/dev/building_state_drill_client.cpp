// coop/dev/building_state_drill_client.cpp -- the building state drill's client legs: each mark is judged once the op before
// it on the same lane has been applied, never while that op is parked or held; see coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_apply.h"
#include "coop/dev/building_state_drill.h"
#include "coop/building/building_enrol.h"  // WalkLivePieces
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/actors/custom_wall.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::building_state_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace CW = ue_wrap::custom_wall;
namespace BS = coop::building_state;
namespace BA = coop::building_adopt;
using coop::rig_verdict::Outcome;

constexpr float kHealthTol = 0.01f;
constexpr float kCrackTol = 0.001f;
constexpr float kOwnDamage = 10.f;       // the client's own damage call, which must change nothing
constexpr uint64_t kSettleBoundMs = 420000;

bool     g_readySaid = false;
uint32_t g_wallEid = 0;          // the wall the host built, as the marks named it
uint32_t g_swapEid = 0;          // the unfinished wall h7 builds a wall from, as its mark named it
std::wstring g_swapKey;

// A mark read off the wire, kept until the op before it on the lane has been applied: a birth can be parked for its class
// to load, a rejoined client's piece waits for its replay.
struct Held {
    BS::Decoded op;
    uint64_t    atMs;
};
std::vector<Held> g_held;

void* CopyOf(uint32_t eid) {
    auto* row = coop::element::BuildingMirrors().Get(eid);
    return row ? row->LiveActor() : nullptr;
}

// How many live pieces carry `key`: a copy built beside one the adoption bound is the second the join drill's FAIL names.
void CountKey(void* ctx, void* actor, void*) {
    auto* c = static_cast<std::pair<const std::wstring*, int>*>(ctx);
    if (ue_wrap::prop::GetInteractableKeyString(actor) == *c->first) ++c->second;
}

// The mark's piece as this client holds it, against what the host said it is. Empty when they agree.
std::string Differ(void* actor, const BS::Mark& m) {
    if (ue_wrap::prop::GetInteractableKeyString(actor) != m.key) return "its key is not the host's";
    Pose pose;
    if (!ReadPose(actor, pose)) return "its pose could not be read";
    std::string diff = PoseDiff(pose, m);
    if (!diff.empty()) return diff;
    char buf[160];
    float have = 0.f;
    if (m.health >= 0.f) {
        if (!CW::ReadHealth(actor, have)) return "its health could not be read";
        if (std::fabs(have - m.health) > kHealthTol) {
            std::snprintf(buf, sizeof(buf), "health %.3f is not the host's %.3f", static_cast<double>(have),
                          static_cast<double>(m.health));
            return buf;
        }
    }
    if (m.crack >= 0.f) {
        if (!CW::ReadCrack(actor, have)) return "its crack could not be read";
        if (std::fabs(have - m.crack) > kCrackTol) {
            std::snprintf(buf, sizeof(buf), "crack %.4f is not the host's %.4f", static_cast<double>(have),
                          static_cast<double>(m.crack));
            return buf;
        }
    }
    return std::string();
}

void Ok(const char* leg, uint8_t step) {
    UE_LOGI("building-state: %s ok at the mark of step %u", leg, static_cast<unsigned>(step));
}

}  // namespace

// A mark for a piece that must stand.
bool JudgeStands(const BS::Decoded& op, const char* leg) {
    void* const copy = CopyOf(op.eid);
    if (!copy) {
        End(Outcome::Fail, "%s: no copy of eid=%u key '%s' stands at the mark of step %u", leg, op.eid,
            Narrow(op.mark.key).c_str(), static_cast<unsigned>(op.mark.step));
        return false;
    }
    const std::string diff = Differ(copy, op.mark);
    if (!diff.empty()) {
        End(Outcome::Fail, "%s: the copy of eid=%u key '%s' differs at the mark of step %u: %s", leg, op.eid,
            Narrow(op.mark.key).c_str(), static_cast<unsigned>(op.mark.step), diff.c_str());
        return false;
    }
    Ok(leg, op.mark.step);
    return true;
}

namespace {

// h4: the client's own damage call on the host's wall must change nothing; decided when the call returns.
bool JudgeOwnDamage() {
    void* const wall = CopyOf(g_wallEid);
    float before = 0.f, after = 0.f;
    void* const fn = wall ? R::FindDispatchFunctionCached(R::ClassOf(wall), L"damage") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!wall || !fn || !f.valid() || !CW::ReadHealth(wall, before) || !f.Set<float>(L"damage", kOwnDamage) ||
        !ue_wrap::Call(wall, f) || !CW::ReadHealth(wall, after)) {
        End(Outcome::Invalid, "h4: the client could not call damage on its copy of the host's wall");
        return false;
    }
    if (std::fabs(before - after) > kHealthTol) {
        End(Outcome::Fail, "h4: the client's own damage call changed its copy's health from %.3f to %.3f",
            static_cast<double>(before), static_cast<double>(after));
        return false;
    }
    UE_LOGI("building-state: h4 ok -- a client's own damage call left its copy's health at %.3f", static_cast<double>(after));
    return true;
}

}  // namespace

// h5, the hit arms' replaced wall and the rug arm's take-up (`leg`): the destroyed piece's copy is gone.
bool JudgeGone(const BS::Decoded& op, const char* leg) {
    void* const copy = CopyOf(op.eid);
    int standing = 0;
    std::pair<const std::wstring*, int> c{&op.mark.key, 0};
    coop::building_enrol::WalkLivePieces(&CountKey, &c);
    standing = c.second;
    if (copy || standing > 0) {
        End(Outcome::Fail, "%s: the host destroyed the piece and its copy still stands at the mark (bound=%d, carrying the key=%d)",
            leg, copy ? 1 : 0, standing);
        return false;
    }
    Ok(leg, op.mark.step);
    return true;
}

namespace {

// How many live pieces carry `key`; -1 when the world could not be walked.
int CountPieces(const std::wstring& key) {
    std::pair<const std::wstring*, int> c{&key, 0};
    return coop::building_enrol::WalkLivePieces(&CountKey, &c) ? c.second : -1;
}

// h6: after the replay settled, a piece of the rejoined world stands once, as the host's mark says it is.
bool JudgeJoinPiece(const BS::Decoded& op) {
    const int n = CountPieces(op.mark.key);
    if (n < 0) {
        End(Outcome::Invalid, "h6: the client's world could not be walked at the mark of step %u",
            static_cast<unsigned>(op.mark.step));
        return false;
    }
    if (n != 1) {
        End(Outcome::Fail, "h6: %d piece(s) carry the key '%s' of the mark of step %u after the replay settled, expected 1", n,
            Narrow(op.mark.key).c_str(), static_cast<unsigned>(op.mark.step));
        return false;
    }
    return JudgeStands(op, "h6");
}

// h7: the host built a wall from the unfinished wall this client confirmed it holds: that copy is gone, the wall stands once.
bool JudgeSwapped(const BS::Decoded& op) {
    const int n = CountPieces(op.mark.key);
    if (n < 0) {
        End(Outcome::Invalid, "h7: the client's world could not be walked at the mark");
        return false;
    }
    const bool unfinishedStands = CopyOf(g_swapEid) != nullptr || (g_swapKey != op.mark.key && CountPieces(g_swapKey) > 0);
    if (unfinishedStands) {
        End(Outcome::Fail, "h7: the host built a wall from the unfinished wall (eid=%u key '%s') and its copy still stands at the "
                           "mark of step %u", g_swapEid, Narrow(g_swapKey).c_str(), static_cast<unsigned>(op.mark.step));
        return false;
    }
    if (n > 1) {
        End(Outcome::Fail, "h7: %d pieces carry the built wall's key '%s' at the mark of step %u, expected 1", n,
            Narrow(op.mark.key).c_str(), static_cast<unsigned>(op.mark.step));
        return false;
    }
    return JudgeStands(op, "h7");  // a missing wall, or one that differs
}

// Whether the op the mark follows has still to be applied: a piece waiting in the table, a mirror a rug step waits for or, on
// the rejoined client, a replay that has not settled.
bool Waits(const BS::Decoded& op) {
    if (IsRejoined() && !BA::ReplaySettled()) return true;
    return coop::building_apply::IsPending(op.eid) || (IsRugArm() && rug::ClientWaits(op));
}

void Judge(const BS::Decoded& op) {
    if (IsRugArm()) {
        rug::ClientJudge(op);
        return;
    }
    switch (op.mark.step) {
    case kStepUnfinished:
        JudgeStands(op, "h1");
        return;
    case kStepWall:
        g_wallEid = op.eid;
        if (JudgeStands(op, "h1")) PS::Mark(Named("bsd-ok2").c_str());
        return;
    case kStepDamaged:
        if (JudgeStands(op, "h2")) PS::Mark(Named("bsd-ok3").c_str());
        return;
    case kStepPoster:
        if (JudgeStands(op, "h3") && (IsPosterArm() || JudgeOwnDamage())) PS::Mark(Named("bsd-ok4").c_str());
        return;
    case kStepGone:
        if (JudgeGone(op, "h5")) PS::Mark(Named("bsd-ok5").c_str());
        return;
    case kStepReplacedGone:  // the hit arms' retry: the word carries the eid, so the host reads this wall's and no earlier one's
        if (JudgeGone(op, "wall_hit_replaced")) PS::Mark(Named("bsd-okrep").c_str(), std::to_string(op.eid));
        return;
    case kStepSwapUnfinished:
        if (JudgeStands(op, "h7")) {
            g_swapEid = op.eid;
            g_swapKey = op.mark.key;
            PS::Mark(Named("bsd-ok6").c_str());
        }
        return;
    case kStepSwapWall:
        if (JudgeSwapped(op)) {
            PS::Mark(Named("bsd-ok7").c_str());
            if (!IsRejoined() && coop::players::Registry::Get().LocalPeerId() == 1) H8Begin();
        }
        return;
    case kStepLife1Done:  // the host heard h8's verdict: the first life is over, and the rejoin may go
        UE_LOGI("building-state: client life 1 done");
        return;
    case kStepWallHit:  // the hit arms: the wall the client's swing damaged, as the host's state and the host's mark say it is
        if (JudgeStands(op, "wall_hit")) PS::Mark(Named("bsd-okhit").c_str());
        return;
    case kStepJoinUnfinished:
    case kStepJoinPoster:
    case kStepJoinSwapWall: JudgeJoinPiece(op); return;
    case kStepJoinWall:
        if (JudgeJoinPiece(op)) {  // the last mark of the rejoin: the pieces before it were judged
            PS::Mark("bsd-h6-ok");
            UE_LOGI("building-state: client life 2 done");
        }
        return;
    default: return;
    }
}

// Judges the held marks in the order they came, each once its op has been applied; a mark whose op never is says INVALID.
void DrainHeld() {
    while (!g_held.empty() && !Done()) {
        const BS::Decoded& op = g_held.front().op;
        if (Waits(op)) {
            if (coop::net::NowMs() - g_held.front().atMs >= kSettleBoundMs)
                End(Outcome::Invalid, "the op for eid=%u was still not applied %llu s after its mark of step %u", op.eid,
                    static_cast<unsigned long long>(kSettleBoundMs / 1000), static_cast<unsigned>(op.mark.step));
            return;
        }
        const BS::Decoded judged = op;
        g_held.erase(g_held.begin());
        Judge(judged);
    }
}

}  // namespace

int CountOf(const std::wstring& key) { return CountPieces(key); }

void ClientOnMark(const BS::Decoded& op) {
    if (Done()) return;
    if (op.op == coop::net::kBuildingStateNailMark) {  // the nail steps' mark
        if (IsNailArm()) nail::ClientOnMark(op);
        return;
    }
    if (op.op != coop::net::kBuildingStateMark || IsNailArm()) return;
    const uint8_t step = op.mark.step;
    // The first life's marks went to the first life; the rejoin's are the join-window wall's and the survivors'.
    const bool wallStep = step == kStepJoinWall || (step >= kStepJoinUnfinished && step != kStepLife1Done &&
                                                    step != kStepWallHit && step != kStepReplacedGone);
    const bool rejoinStep = IsRugArm() ? step >= rug::kStepJoinFirst : wallStep;
    const bool mine = IsRejoined() ? rejoinStep : !rejoinStep;
    if (mine) g_held.push_back(Held{op, coop::net::NowMs()});
}

void ClientTick(coop::net::Session&) {
    if (Done()) return;
    // A New Game never loads nail_C, and the wall arms keep it that way: a host wall's destroy must apply on a client whose
    // world has no nail class, the play case.
    if (!g_readySaid && BA::ReplaySettled()) {
        g_readySaid = true;
        PS::Mark(Named("bsd-ready").c_str());
        UE_LOGI("building-state: client slot %u settled its first replay", static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
        if (IsRugArm() && !rug::ShowsCustomPictures()) return;
    }
    if (IsNailArm()) {
        nail::ClientTick();
        return;
    }
    if (IsHitArm()) hit::ClientTick();
    else H8Tick();
    DrainHeld();
}

}  // namespace coop::dev::building_state_drill::detail
