// coop/dev/join_resend_drill.cpp -- see coop/dev/join_resend_drill.h.

#include "coop/dev/join_resend_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/input/input_owner.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/join_curtain_state.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/input_mode.h"
#include "ui/join_cover.h"
#include "ui/native_keys.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::join_resend_drill {
namespace {

namespace CS = coop::join_curtain_state;
namespace IM = ue_wrap::input_mode;
namespace JC = ui::join_cover;
namespace JP = coop::join_progress;
namespace RV = coop::rig_verdict;
namespace WLE = coop::world_load_episode;

constexpr const char* kTag = "join-resend";
// Ticks an event may be missing before the drill cannot judge: the second world, the key, the cover's 0.4 s fade.
constexpr int kWaitTicks = 1800;

enum class Arm { Off, On, Red };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::join_resend_drill);
        if (s == "on") return Arm::On;
        if (s == "red") return Arm::Red;
        return Arm::Off;
    }();
    return a;
}

enum class Stage { Joining, Asked, Keyed, Lifting, Done };

// Game thread, except g_joined (set by the milestone, which any thread may say).
Stage g_stage = Stage::Joining;
std::atomic<bool> g_joined{false};
int g_waitTicks = 0;
int g_keySeenTicks = 0;        // ticks since the window saw the posted Escape
uint64_t g_upMs = 0;           // when the drill first saw the second world's cover
uint64_t g_takenMs = 0;        // when it saw the Escape taken
uint32_t g_cancelsBefore = 0;  // the cover's Cancel count before the Escape
uint32_t g_keysBefore = 0;     // the window's count of Escape and Enter before it

void Finish(RV::Outcome outcome, const char* why) {
    RV::Say(kTag, outcome, "%s", why);
    g_stage = Stage::Done;
}

// Whether the wait for an event has run past its bound; said as INVALID with `why`.
bool PastBound(const char* why) {
    if (++g_waitTicks <= kWaitTicks) return false;
    Finish(RV::Outcome::Invalid, why);
    return true;
}

void Ask(coop::net::Session& session) {
    if (JC::Up() || CS::Get() != CS::Request::Hidden || WLE::InReconcileWindow()) {
        PastBound("the join's own cover never went down");
        return;
    }
    if (!session.SendReliableToSlot(0, coop::net::ReliableKind::ClientWorldReady, nullptr, 0)) {
        Finish(RV::Outcome::Invalid, "the second announce was not sent");
        return;
    }
    UE_LOGI("join-resend: announced world-ready again, in the game and with no cover up");
    g_waitTicks = 0;
    g_stage = Stage::Asked;
}

void PressOnCover() {
    if (!JC::Up()) {
        PastBound("the host sent no second world, or no cover came up for it");
        return;
    }
    if (JP::Active()) {
        Finish(RV::Outcome::Fail, "a join is under way behind the second world's cover");
        return;
    }
    if (JC::CurrentStep() != JC::Step::Receiving) {
        RV::Say(kTag, RV::Outcome::Fail, "the second world's cover says %s", JC::StepName(JC::CurrentStep()));
        g_stage = Stage::Done;
        return;
    }
    if (!JC::CancelButton()) {
        Finish(RV::Outcome::Fail, "the second world's cover offers no Cancel");
        return;
    }
    g_upMs = ::GetTickCount64();
    g_cancelsBefore = JC::CancelPresses();
    g_keysBefore = ui::native_keys::ModalKeysSeen();
    if (!coop::dev::game_window::PostKeyPress(VK_ESCAPE)) {
        Finish(RV::Outcome::Invalid, "no game window to post Escape to");
        return;
    }
    UE_LOGI("join-resend: the second world's cover is up; posted Escape");
    g_waitTicks = 0;
    g_stage = Stage::Keyed;
}

void AwaitTaken() {
    const bool taken = JC::CancelPresses() != g_cancelsBefore;
    // The host's world complete lifts the cover by itself, so past it nothing says what the Escape did.
    if (!WLE::InReconcileWindow()) {
        Finish(RV::Outcome::Invalid, "the host's second world was in before the Escape was judged");
        return;
    }
    if (taken) {
        if (CS::Get() == CS::Request::Shown) {
            Finish(RV::Outcome::Fail, "the cover took the Escape and is still asked for");
            return;
        }
        g_takenMs = ::GetTickCount64();
        g_waitTicks = 0;
        g_stage = Stage::Lifting;
        return;
    }
    if (ui::native_keys::ModalKeysSeen() != g_keysBefore) {
        // The window handed it on; the surface takes it on the game thread, a tick behind at most.
        if (++g_keySeenTicks > 2) Finish(RV::Outcome::Fail, "the cover did not take the Escape");
        return;
    }
    PastBound("the posted Escape never reached the window");
}

void Lift() {
    if (JC::Up()) {
        PastBound("the cover was still up past the bound after the Escape, so its lift is not judged");
        return;
    }
    bool gameOnly = false;
    void* const pc = IM::LocalPlayerController();
    bool cursor = true;
    if (!coop::input::input_owner::GameInputModeSeen(gameOnly) || !pc || !IM::CursorShown(pc, cursor)) {
        Finish(RV::Outcome::Invalid, "the game's input mode or cursor cannot be read once the cover is down");
        return;
    }
    if (!gameOnly || cursor) {
        RV::Say(kTag, RV::Outcome::Fail, "the cover is down, but input the game's alone=%d, cursor shown=%d",
                gameOnly ? 1 : 0, cursor ? 1 : 0);
        g_stage = Stage::Done;
        return;
    }
    const uint64_t now = ::GetTickCount64();
    RV::Say(kTag, RV::Outcome::Pass, "Escape was taken %llu ms after the second world's cover came up and the cover was "
            "down %llu ms later; the player is in the session", static_cast<unsigned long long>(g_takenMs - g_upMs),
            static_cast<unsigned long long>(now - g_takenMs));
    g_stage = Stage::Done;
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (WhichArm() == Arm::Off || !milestone || std::strcmp(milestone, "joined") != 0) return;
    g_joined.store(true, std::memory_order_release);
}

bool CancelIgnored() { return WhichArm() == Arm::Red; }

void OnFrameTail(coop::net::Session* session) {
    if (WhichArm() == Arm::Off || g_stage == Stage::Done || !g_joined.load(std::memory_order_acquire)) return;
    if (!session || !session->running() || session->role() != coop::net::Role::Client) {
        const bool pressed = g_stage == Stage::Keyed || g_stage == Stage::Lifting;
        Finish(pressed ? RV::Outcome::Fail : RV::Outcome::Invalid,
               pressed ? "the session ended after the Escape" : "the session ended before the Escape");
        return;
    }
    switch (g_stage) {
    case Stage::Joining: Ask(*session); return;
    case Stage::Asked: PressOnCover(); return;
    case Stage::Keyed: AwaitTaken(); return;
    case Stage::Lifting: Lift(); return;
    case Stage::Done: return;
    }
}

}  // namespace coop::dev::join_resend_drill
