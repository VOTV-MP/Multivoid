// coop/dev/building_state_drill_h8.cpp -- the building state drill's h8, on the first client: a client's own building tools
// are cancelled and ask for the hint (building_inert's six rows). Each tool is one the host stood and this client took in hand
// as the probe's p6 does (its mirror unparked, then Hold Object); the drill then calls the row's function by reflection, and
// the verdict is read from the row's own counters and from the pieces standing, never from a hint on the screen. All the
// tools' calls run, then one verdict; see coop/dev/building_state_drill.h.

#include "building_state_drill_detail.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_inert.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_key_index.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdint>
#include <sstream>
#include <string>

namespace coop::dev::building_state_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace HB = coop::hand_item;
namespace PK = coop::prop_key_index;
namespace BI = coop::building_inert;
using coop::rig_verdict::Outcome;
using BI::dev::Act;

constexpr int      kTools = 4;
constexpr uint64_t kBoundMs = 90000;   // a tool's mirror stands, is free, and is in the hand within this: a bound says INVALID
constexpr const char* kStageSig = "bsd-h8-stage";   // host to first client: the four tools' keys, in kToolClass order

// The tools in the order the host stands them, and the class each becomes in the hand.
constexpr const wchar_t* kToolClass[kTools] = {L"prop_wallfixer_C", L"prop_wallbuilder_C", L"prop_poster_C", L"prop_nail_C"};

constexpr const char* kToolName[kTools] = {"cheat wallfixer", "wallbuilder", "poster", "nail"};

constexpr const char* kActName[static_cast<size_t>(Act::Count)] = {
    "wallbuilder press", "wallbuilder addWall", "poster put", "held nail press", "tryGetNail", "cheat wallfixer loop"};

enum class St : uint8_t { Idle, WaitStage, Find, Gather, WaitHand, Over };

struct H8 {
    St           st = St::Idle;
    int          tool = 0;
    uint64_t     sinceMs = 0;
    std::wstring keys[kTools];
    uint32_t     baseCancelled[static_cast<size_t>(Act::Count)] = {};
    uint32_t     baseRequested[static_cast<size_t>(Act::Count)] = {};
    std::string  fails;     // every act that went wrong, said together in the one verdict
} g;

void To(St s) {
    g.st = s;
    g.sinceMs = coop::net::NowMs();
}

bool Late() { return coop::net::NowMs() - g.sinceMs >= kBoundMs; }

void Fail(const char* act, const char* what) {
    if (!g.fails.empty()) g.fails += "; ";
    g.fails += std::string(act) + ": " + what;
}

void Invalid(const char* what) {
    To(St::Over);
    End(Outcome::Invalid, "h8: %s (tool %d of %d)", what, g.tool + 1, kTools);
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

// The calls on tool `i`, in the hand. A piece born in them is a fail of the act; false when a call could not run.
bool ActOn(int i, void* hand, void* player) {
    const int before = Pieces();
    if (before < 0) return false;
    switch (i) {
    case 0:   // the cheat fixer's loop: `cheat` written true, as a cheat fixer holds it
        if (!SetBool(hand, L"cheat", true) || !CallNamed(hand, L"fixing", nullptr)) return false;
        break;
    case 1: {  // the wallbuilder's press, and addWall with `editing` set as a held press leaves it
        bool editing = true;
        if (!CallNamed(hand, L"playerHandUse_LMB", player) || !SetBool(hand, L"editing", true) ||
            !CallNamed(hand, L"addWall", nullptr) || !GetBool(hand, L"editing", editing))
            return false;
        if (editing) Fail(kActName[static_cast<size_t>(Act::BuilderAdd)], "the tool's editing was left set");
        break;
    }
    case 2:    // a poster put by the held poster prop
        if (!CallNamed(hand, L"put", nullptr)) return false;
        break;
    default: {  // the held nail's press, then tryGetNail on this player with `success` set true beforehand
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(player), L"tryGetNail");
        ue_wrap::ParamFrame f(fn);
        if (!CallNamed(hand, L"playerHandUse_LMB", player) || !fn || !f.valid() || !f.Set<bool>(L"success", true) ||
            !ue_wrap::Call(player, f))
            return false;
        if (f.Get<bool>(L"success"))
            Fail(kActName[static_cast<size_t>(Act::TryGetNail)], "its success came back true");
        break;
    }
    }
    const int after = Pieces();
    if (after < 0) return false;
    if (after != before) Fail(kToolName[i], "a building piece was born in the call's frame");
    return true;
}

// The one verdict, said once every tool's calls have run: each row cancelled and asked for the hint at least once since
// h8 began.
void Judge() {
    for (size_t a = 0; a < static_cast<size_t>(Act::Count); ++a) {
        const Act act = static_cast<Act>(a);
        if (BI::dev::Cancelled(act) <= g.baseCancelled[a]) Fail(kActName[a], "the row did not cancel");
        else if (BI::dev::HintRequested(act) <= g.baseRequested[a]) Fail(kActName[a], "no hint was asked for");
    }
    To(St::Over);
    if (!g.fails.empty()) {
        End(Outcome::Fail, "h8: a client's own build tools are not all inert and told: %s", g.fails.c_str());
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
    void* const player = coop::players::Registry::Get().Local();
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
        To(St::Find);
        return;
    }
    case St::Find:
        if (PK::Find(g.keys[g.tool])) {
            To(St::Gather);
        } else if (Late()) {
            Invalid("a tool the host stood never stood on this client");
        }
        return;
    case St::Gather: {   // a copy the host's drive still parks has physics off, and Hold Object refuses it
        void* const tool = PK::Find(g.keys[g.tool]);
        if (!tool) {
            Invalid("the tool's copy was gone before it could be taken");
            return;
        }
        if (coop::prop_drive_stream::IsParked(tool) || !E::IsActorRootSimulatingPhysics(tool)) {
            if (Late()) Invalid("the tool's copy stayed parked or without physics");
            return;
        }
        bool collected = false;
        if (!player || !E::CallMainPlayerHoldObject(player, tool, collected) || !collected) {
            Invalid("Hold Object did not take the tool");
            return;
        }
        To(St::WaitHand);
        return;
    }
    case St::WaitHand: {
        void* const hand = HB::LocalHandActor();
        if (!hand || R::ClassNameOf(hand) != kToolClass[g.tool]) {
            if (Late()) Invalid("the hand never held the tool");
            return;
        }
        if (!ActOn(g.tool, hand, player)) {
            Invalid("a call on the tool could not run");
            return;
        }
        if (++g.tool < kTools) To(St::Find);
        else Judge();
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::building_state_drill::detail
