// coop/dev/access_drill_guest.cpp -- the access drill's guest: it leaves to the menu and joins by address as a player
// does, and answers each dial with what came of it: `in`, or the refusal's id. See coop/dev/access_drill.h. A leave is
// over when this world is the menu, the session has stopped and no join is under way.

#include "access_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // GuestReady (src-local)
#include "drill_turns.h"           // the numbered commands (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/peer_admission.h"  // the hold on a finished proof
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"
#include "harness/session_runtime.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_save.h"  // ReturnToMainMenu
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <string>

namespace coop::dev::access_drill::detail {
namespace {

namespace TU = coop::dev::drill_turns;
namespace ST = coop::dev::drill_stage;
namespace JP = coop::join_progress;
namespace PA = coop::net::peer_admission;
namespace WI = ue_wrap::world_identity;
using TU::OnGT;

constexpr int kLeaveBoundS = 120;
constexpr int kOutcomeBoundS = 180;
constexpr int kWorldBoundS = 600;
// Under the host's 30 s for a proof, counted from its accept, which came before the hold began.
constexpr ULONGLONG kHoldMostMs = 28'000;

ULONGLONG g_heldAt = 0;

bool InMenu() {
    return !harness::session_runtime::Session().running() && WI::CurrentWorldKind() == WI::WorldKind::Other &&
           !JP::Active();
}

// What has come of the dial under way; empty while nothing has. Game thread.
std::string Outcome() {
    JP::Notice notice;
    if (JP::PeekNotice(notice)) return coop::net::Describe(notice.code).id;
    const JP::View v = JP::Snapshot();
    if (v.phase > JP::Phase::Connecting || (v.phase == JP::Phase::Connecting && v.stage >= JP::Stage::Joining))
        return kIn;
    return {};
}

std::string AwaitOutcome() {
    std::string out;
    if (!TU::Poll("the join's outcome", kOutcomeBoundS, [&] {
            out = Outcome();
            return !out.empty();
        }))
        return "INVALID the join came to nothing";
    UE_LOGI("access: guest: the join's outcome is %hs", out.c_str());
    return "ok " + out;
}

// From the menu: a dial by address with `password`, or with none.
std::string Dial(const char* password) {
    if (!TU::Poll("the menu, with no session and no join", kLeaveBoundS, [] { return InMenu(); }))
        return "INVALID this player is not back at the menu";
    bool dialed = false;
    OnGT([&] {
        JP::ClearNotice();
        if (password) coop::session_manager::SetJoinPassword(password);
        dialed = coop::session_manager::ConnectDirect(
            coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
            std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port)));
    });
    UE_LOGI("access: guest: dialing by address, %hs password -> %hs", password ? "with a" : "with no",
            dialed ? "queued" : "refused");
    return dialed ? std::string() : std::string("INVALID the dial was not accepted");
}

std::string Join(const char* password) {
    const std::string bad = Dial(password);
    return bad.empty() ? AwaitOutcome() : bad;
}

std::string Hold() {
    PA::DrillHoldProof(true);
    const std::string bad = Dial(kSecond);
    if (!bad.empty()) {
        PA::DrillHoldProof(false);
        return bad;
    }
    std::string ended;
    bool held = false;
    TU::Poll("the proof to be held", kOutcomeBoundS, [&] {
        held = PA::DrillProofHeld();
        if (!held) ended = Outcome();
        return held || !ended.empty();
    });
    if (held) {
        g_heldAt = ::GetTickCount64();
        UE_LOGI("access: guest: the proof is finished and held");
        return "ok held";
    }
    PA::DrillHoldProof(false);
    return ended.empty() ? std::string("INVALID no challenge came to be answered") : "ok " + ended;
}

std::string Release() {
    std::string ended;
    OnGT([&] { ended = Outcome(); });
    const ULONGLONG heldMs = ::GetTickCount64() - g_heldAt;
    PA::DrillHoldProof(false);
    UE_LOGI("access: guest: the proof let go after %llu ms", static_cast<unsigned long long>(heldMs));
    if (!ended.empty()) return "INVALID the join ended while its proof was held: " + ended;
    if (heldMs >= kHoldMostMs) return "INVALID the hold reached the host's deadline for a proof";
    return AwaitOutcome();
}

std::string World() {
    if (!TU::Poll("this player in the host's world", kWorldBoundS, [] { return ST::GuestReady(); }))
        return "INVALID this player never stood in the host's world";
    OnGT([] { TU::Heal(); });
    UE_LOGI("access: guest: in the host's world");
    return "ok";
}

std::string Leave() {
    bool asked = false;
    OnGT([&] { asked = ue_wrap::engine::ReturnToMainMenu(); });
    if (!asked) return "INVALID the return to the main menu could not be asked";
    if (!TU::Poll("the menu, with no session and no join", kLeaveBoundS, [] { return InMenu(); }))
        return "INVALID this player never reached the menu";
    UE_LOGI("access: guest: left, at the menu");
    return "ok";
}

std::string Run(int, const std::string& command) {
    if (command == kCmdWorld) return World();
    if (command == kCmdLeave) return Leave();
    if (command == kCmdJoinSecond) return Join(kSecond);
    if (command == kCmdJoinNone) return Join(nullptr);
    if (command == kCmdHoldSecond) return Hold();
    if (command == kCmdRelease) return Release();
    return "INVALID no such command: " + command;
}

}  // namespace

void RunGuest() {
    TU::RunGuest(&ST::GuestReady, "", [] {}, &Run);
}

}  // namespace coop::dev::access_drill::detail
