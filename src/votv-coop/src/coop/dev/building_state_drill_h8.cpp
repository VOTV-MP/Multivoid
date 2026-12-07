// coop/dev/building_state_drill_h8.cpp -- the building state drill's h8, on the first client: a client's own building tools
// are cancelled and ask for the hint (building_inert's six rows). Every row cancels at its PRE, before the body, so the tools
// need no hand: once the mirrors of the four tools the host stood are bound here, the drill calls the six functions by
// reflection in ONE frame, and decides at once from the rows' own counters, the pieces standing, the wallbuilder's `editing`
// and tryGetNail's `success` -- never from a hint on the screen. See coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_inert.h"
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <sstream>
#include <string>

namespace coop::dev::building_state_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace PK = coop::prop_key_index;
namespace BI = coop::building_inert;
using coop::rig_verdict::Outcome;
using BI::dev::Act;

constexpr int      kTools = 4;
constexpr uint64_t kBoundMs = 90000;   // the stage line and the four mirrors come within this: a bound says INVALID
constexpr const char* kStageSig = "bsd-h8-stage";   // host to first client: the four tools' keys, in the order below

// The tools in the order the host stands them.
enum Tool : int { Fixer, Builder, Poster, Nail };

constexpr const char* kToolName[kTools] = {"cheat wallfixer", "wallbuilder", "poster", "nail"};

constexpr const char* kActName[static_cast<size_t>(Act::Count)] = {
    "wallbuilder press", "wallbuilder addWall", "poster put", "held nail press", "tryGetNail", "cheat wallfixer loop"};

enum class St : uint8_t { Idle, WaitStage, Bind, Over };

struct H8 {
    St           st = St::Idle;
    uint64_t     sinceMs = 0;
    std::wstring keys[kTools];
    uint32_t     baseCancelled[static_cast<size_t>(Act::Count)] = {};
    uint32_t     baseRequested[static_cast<size_t>(Act::Count)] = {};
    std::string  fails;      // every act that went wrong, said together in the one verdict
    std::string  couldNot;   // every call that could not run: INVALID, unless an act already failed
} g;

void To(St s) {
    g.st = s;
    g.sinceMs = coop::net::NowMs();
}

bool Late() { return coop::net::NowMs() - g.sinceMs >= kBoundMs; }

void Append(std::string& to, const char* act, const char* what) {
    if (!to.empty()) to += "; ";
    to += std::string(act) + ": " + what;
}

void Fail(const char* act, const char* what) { Append(g.fails, act, what); }
void CouldNot(const char* act, const char* what) { Append(g.couldNot, act, what); }

void Invalid(const char* what) {
    To(St::Over);
    End(Outcome::Invalid, "h8: %s", what);
}

void CountPiece(void* ctx, void*, void*) { ++*static_cast<int*>(ctx); }
// How many building pieces stand; -1 when the world could not be walked.
int Pieces() {
    int n = 0;
    return coop::building_enrol::WalkLivePieces(&CountPiece, &n) ? n : -1;
}

bool SetBool(void* obj, const wchar_t* name, bool value) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    uint8_t& b = *(static_cast<uint8_t*>(obj) + off);
    b = value ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}

bool GetBool(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    out = (*(static_cast<const uint8_t*>(obj) + off) & mask) != 0;
    return true;
}

// The function by reflection on `obj`, with the player parameter when `player` is given.
bool CallNamed(void* obj, const wchar_t* name, void* player) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), name);
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || (player && !f.Set<void*>(L"player", player))) return false;
    return ue_wrap::Call(obj, f);
}

// The calls on one tool's mirror, bracketed by a count of the building pieces: a piece born in them is a fail of the tool.
// A call that cannot run is said as such and the next tool goes on.
void ActOn(Tool t, void* mirror, void* player) {
    const int before = Pieces();
    bool ran = before >= 0;
    switch (t) {
    case Fixer:   // the cheat fixer's loop: `cheat` written true, as a cheat fixer holds it
        ran = ran && SetBool(mirror, L"cheat", true) && CallNamed(mirror, L"fixing", nullptr);
        break;
    case Builder: {  // the press, then addWall with `editing` set as a held press leaves it
        bool editing = true;
        ran = ran && CallNamed(mirror, L"playerHandUse_LMB", player) && SetBool(mirror, L"editing", true) &&
              CallNamed(mirror, L"addWall", nullptr) && GetBool(mirror, L"editing", editing);
        if (ran && editing) Fail(kActName[static_cast<size_t>(Act::BuilderAdd)], "the tool's editing was left set");
        break;
    }
    case Poster:
        ran = ran && CallNamed(mirror, L"put", nullptr);
        break;
    case Nail: {  // the held nail's press, then tryGetNail on this player with `success` set true beforehand
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(player), L"tryGetNail");
        ue_wrap::ParamFrame f(fn);
        ran = ran && CallNamed(mirror, L"playerHandUse_LMB", player) && fn && f.valid() && f.Set<bool>(L"success", true) &&
              ue_wrap::Call(player, f);
        if (ran && f.Get<bool>(L"success")) Fail(kActName[static_cast<size_t>(Act::TryGetNail)], "its success came back true");
        break;
    }
    }
    if (!ran) {
        CouldNot(kToolName[t], "a call could not run");
        return;
    }
    const int after = Pieces();
    if (after < 0) CouldNot(kToolName[t], "the world could not be walked after the calls");
    else if (after != before) Fail(kToolName[t], "a building piece was born in the call's frame");
}

// The one verdict, said at once after the last call: each row cancelled and asked for the hint at least once since h8
// began. A fail is said even when a call could not run.
void Judge() {
    for (size_t a = 0; a < static_cast<size_t>(Act::Count); ++a) {
        const Act act = static_cast<Act>(a);
        if (BI::dev::Cancelled(act) <= g.baseCancelled[a]) Fail(kActName[a], "the row did not cancel");
        else if (BI::dev::HintRequested(act) <= g.baseRequested[a]) Fail(kActName[a], "no hint was asked for");
    }
    To(St::Over);
    if (!g.fails.empty()) {
        End(Outcome::Fail, "h8: a client's own build tools are not all inert and told: %s%s%s", g.fails.c_str(),
            g.couldNot.empty() ? "" : " (and could not run: ", g.couldNot.empty() ? "" : (g.couldNot + ")").c_str());
        return;
    }
    if (!g.couldNot.empty()) {
        End(Outcome::Invalid, "h8: %s", g.couldNot.c_str());
        return;
    }
    UE_LOGI("building-state: h8 ok -- all six rows cancelled and asked for the hint");
    PS::Mark(Named("bsd-ok8").c_str());
}

}  // namespace

void H8Begin() {
    for (size_t a = 0; a < static_cast<size_t>(Act::Count); ++a) {
        g.baseCancelled[a] = BI::dev::Cancelled(static_cast<Act>(a));
        g.baseRequested[a] = BI::dev::HintRequested(static_cast<Act>(a));
    }
    To(St::WaitStage);
}

void H8Tick() {
    if (g.st == St::Idle || g.st == St::Over || Done()) return;
    switch (g.st) {
    case St::WaitStage: {
        std::string text;
        if (!PS::Peek(kStageSig, text)) {
            if (Late()) Invalid("the host staged no tools");
            return;
        }
        std::istringstream words(text);
        for (int i = 0; i < kTools; ++i) {
            std::string key;
            words >> key;
            g.keys[i] = std::wstring(key.begin(), key.end());
            if (g.keys[i].empty()) {
                Invalid("the host's stage named fewer tools than asked");
                return;
            }
        }
        To(St::Bind);
        return;
    }
    case St::Bind: {   // the four mirrors are bound: an event of the prop lane; the bound alone says INVALID
        void* mirror[kTools];
        for (int i = 0; i < kTools; ++i) {
            mirror[i] = PK::Find(g.keys[i]);
            if (!mirror[i]) {
                if (Late()) Invalid("a tool the host stood never stood on this client");
                return;
            }
        }
        void* const player = coop::players::Registry::Get().Local();
        if (!player) {
            Invalid("this client has no local player");
            return;
        }
        for (int i = 0; i < kTools; ++i) ActOn(static_cast<Tool>(i), mirror[i], player);
        Judge();
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::building_state_drill::detail
