// coop/dev/building_state_drill_h8.cpp -- the building state drill's h8, on the first client: a client's own cheat wallfixer
// changes no wall and asks for the hint (building_inert's one tool row). The row cancels at its PRE, before the body, so the
// tool needs no hand: once the mirror of the tool the host stood is bound here, the drill calls its loop by reflection and
// decides at once from the row's own counters, never from a hint on the screen. A client's other tools are asked of the host
// (coop/dev/build_place_drill). See coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_inert.h"
#include "coop/net/net_clock.h"
#include "coop/props/prop_key_index.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>

namespace coop::dev::building_state_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace PK = coop::prop_key_index;
namespace BI = coop::building_inert;
using coop::rig_verdict::Outcome;

constexpr uint64_t kBoundMs = 90000;   // the stage line and the tool's mirror come within this: a bound says INVALID
constexpr const char* kStageSig = "bsd-h8-stage";   // host to first client: the tool's key

enum class St : uint8_t { Idle, WaitStage, Bind, Over };

struct H8 {
    St           st = St::Idle;
    uint64_t     sinceMs = 0;
    std::wstring key;
    uint32_t     baseCancelled = 0;
    uint32_t     baseRequested = 0;
} g;

void To(St s) {
    g.st = s;
    g.sinceMs = coop::net::NowMs();
}

bool Late() { return coop::net::NowMs() - g.sinceMs >= kBoundMs; }

void Say(Outcome outcome, const char* what) {
    To(St::Over);
    End(outcome, "h8: %s", what);
}

void CountPiece(void* ctx, void*, void*) { ++*static_cast<int*>(ctx); }
// How many building pieces stand; -1 when the world could not be walked.
int Pieces() {
    int n = 0;
    return coop::building_enrol::WalkLivePieces(&CountPiece, &n) ? n : -1;
}

// The loop of a wallfixer with `cheat` written true, as a cheat one holds it.
bool RunCheatFixer(void* fixer) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(fixer), L"cheat", off, mask) || off < 0) return false;
    static_cast<uint8_t*>(fixer)[off] |= mask;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(fixer), L"fixing");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(fixer, f);
}

void Judge(void* fixer) {
    const int before = Pieces();
    if (before < 0 || !RunCheatFixer(fixer)) return Say(Outcome::Invalid, "the cheat wallfixer's loop could not run");
    if (Pieces() != before) return Say(Outcome::Fail, "a building piece came or went in the cheat wallfixer's call");
    if (BI::dev::Cancelled() <= g.baseCancelled) return Say(Outcome::Fail, "a client's own cheat wallfixer was not cancelled");
    if (BI::dev::HintRequested() <= g.baseRequested) return Say(Outcome::Fail, "a client's cheat wallfixer asked for no hint");
    To(St::Over);
    UE_LOGI("building-state: h8 ok -- the cheat wallfixer's row cancelled and asked for the hint");
    PS::Mark(Named("bsd-ok8").c_str());
}

}  // namespace

void H8Begin() {
    g.baseCancelled = BI::dev::Cancelled();
    g.baseRequested = BI::dev::HintRequested();
    To(St::WaitStage);
}

void H8Tick() {
    if (g.st == St::Idle || g.st == St::Over || Done()) return;
    if (g.st == St::WaitStage) {
        std::string text;
        if (!PS::Peek(kStageSig, text)) {
            if (Late()) Say(Outcome::Invalid, "the host staged no tool");
            return;
        }
        g.key.assign(text.begin(), text.end());
        while (!g.key.empty() && g.key.back() <= L' ') g.key.pop_back();
        if (g.key.empty()) return Say(Outcome::Invalid, "the host's stage named no tool");
        To(St::Bind);
        return;
    }
    // The mirror is bound: an event of the prop lane; the bound alone says INVALID.
    void* const fixer = PK::Find(g.key);
    if (fixer) Judge(fixer);
    else if (Late()) Say(Outcome::Invalid, "the tool the host stood never stood on this client");
}

}  // namespace coop::dev::building_state_drill::detail
