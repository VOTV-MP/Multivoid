// coop/dev/join_cover_drill.cpp -- see coop/dev/join_cover_drill.h.

#include "coop/dev/join_cover_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/cover_watch.h"
#include "coop/dev/presented_frame.h"
#include "coop/input/input_owner.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/input_mode.h"
#include "ui/join_cover.h"
#include "ui/native_surface.h"
#include "ui/server_browser_page.h"
#include "ui/server_browser_surface.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::join_cover_drill {
namespace {

namespace JP = coop::join_progress;
namespace JC = ui::join_cover;
namespace SF = ui::native_surface;
namespace CW = coop::dev::cover_watch;
namespace RV = coop::rig_verdict;
namespace IM = ue_wrap::input_mode;

constexpr const char* kTag = "join-cover";
// How long the drill waits for the cover to go down, the event it judges. Past it the verdict is INVALID.
constexpr uint64_t kLiftBoundMs = 10000;

enum class Arm { Off, On, Red };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::join_cover_drill);
        if (s == "on") return Arm::On;
        if (s == "red") return Arm::Red;
        return Arm::Off;
    }();
    return a;
}

enum class Stage { Dial, Pressed, Joining, Lifting, Done };

// Game thread, except g_joined and g_joinedMs (set by the milestone, which any thread may say).
Stage g_stage = Stage::Dial;
int g_modalsBefore = 0;          // dialogs held before the join
JC::Step g_step = JC::Step::None;
unsigned g_seenSteps = 0;        // one bit for each step line 1 named
std::atomic<uint64_t> g_joinedMs{0};
std::atomic<bool> g_joined{false};

void Finish(RV::Outcome outcome, const char* why) {
    CW::Stop();
    RV::Say(kTag, outcome, "%s", why);
    g_stage = Stage::Done;
}

// True when a frame has been presented with no cover standing, which is said at once.
bool SaidUncovered(const CW::Count& c) {
    if (c.uncovered == 0) return false;
    CW::Stop();
    if (c.offViewport > 0)
        RV::Say(kTag, RV::Outcome::Fail, "the cover stood by our flag and not on the viewport, %s the new world came up",
                c.firstAfterWorld ? "after" : "before");
    else
        RV::Say(kTag, RV::Outcome::Fail, "presented frame %u since the press had no cover standing, %s the new world came up",
                c.firstUncovered, c.firstAfterWorld ? "after" : "before");
    g_stage = Stage::Done;
    return true;
}

// The steps seen, then the ones the join skipped.
std::string Steps() {
    std::string seen, skipped;
    for (int i = static_cast<int>(JC::Step::Connecting); i <= static_cast<int>(JC::Step::Receiving); ++i) {
        std::string& into = (g_seenSteps & (1u << i)) ? seen : skipped;
        if (!into.empty()) into += ", ";
        into += JC::StepName(static_cast<JC::Step>(i));
    }
    return seen + "; skipped: " + (skipped.empty() ? std::string("none") : skipped);
}

void Dial() {
    if (JP::Active()) {
        Finish(RV::Outcome::Invalid, "a join was under way before the drill dialed: run the client with no net role");
        return;
    }
    if (!ui::server_browser_surface::IsOpen()) return;
    const std::string addr = coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
                             std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
    g_modalsBefore = SF::ModalCount();
    if (!coop::session_manager::ConnectDirect(addr)) {
        Finish(RV::Outcome::Invalid, "the dial from the open browser was not accepted");
        return;
    }
    ui::server_browser_page::Close();
    UE_LOGI("join-cover: dialed %s", ue_wrap::log::Addr(addr).c_str());
    g_stage = Stage::Pressed;
}

void Join() {
    CW::CheckViewport();
    if (SaidUncovered(CW::Read())) return;
    if (JC::Up()) {
        const JC::Step step = JC::CurrentStep();
        if (step != JC::Step::None && step != g_step) {
            if (step == JC::Step::Leaving) {
                Finish(RV::Outcome::Fail, "the cover says the player is being taken out of the world");
                return;
            }
            if (step < g_step) {
                CW::Stop();
                RV::Say(kTag, RV::Outcome::Fail, "line 1 went back from %s to %s", JC::StepName(g_step), JC::StepName(step));
                g_stage = Stage::Done;
                return;
            }
            g_step = step;
            g_seenSteps |= 1u << static_cast<int>(step);
        }
    }
    if (g_joined.load(std::memory_order_acquire)) {
        g_stage = Stage::Lifting;
    } else if (!JP::Active()) {
        Finish(RV::Outcome::Invalid, "the join ended before it completed");
    }
}

void Lift() {
    const CW::Count c = CW::Read();
    if (SaidUncovered(c)) return;
    if (c.presents == 0) {
        Finish(RV::Outcome::Invalid, "no frame was presented during the join: the window was not presenting");
        return;
    }
    if (c.worlds == 0) {
        Finish(RV::Outcome::Invalid, "no new world came up during the join");
        return;
    }
    const uint64_t sinceJoined = ::GetTickCount64() - g_joinedMs.load(std::memory_order_relaxed);
    if (JC::Up()) {   // the cover going down is the event judged
        if (sinceJoined >= kLiftBoundMs)
            Finish(RV::Outcome::Invalid, "the cover was still up 10 s after joined, so its lift is not judged");
        return;
    }
    bool gameOnly = false;
    if (!coop::input::input_owner::GameInputModeSeen(gameOnly)) {
        Finish(RV::Outcome::Invalid, "the game's input mode announcements are not being heard");
        return;
    }
    void* const pc = IM::LocalPlayerController();
    bool cursor = true;
    if (!pc || !IM::CursorShown(pc, cursor)) {
        Finish(RV::Outcome::Invalid, "the cursor cannot be read once the cover is down");
        return;
    }
    const int modals = SF::ModalCount();
    if (gameOnly && !cursor && modals <= g_modalsBefore) {
        RV::Say(kTag, RV::Outcome::Pass, "%u presented frames all covered; the cover went down %llu ms after joined; line 1 "
                "named %s", c.presents, static_cast<unsigned long long>(sinceJoined), Steps().c_str());
        UE_LOGI("join-cover: DONE on client");
        g_stage = Stage::Done;
        return;
    }
    RV::Say(kTag, RV::Outcome::Fail, "the cover is down, but input the game's alone=%d, cursor shown=%d, dialogs held=%d "
            "(%d before the join)", gameOnly ? 1 : 0, cursor ? 1 : 0, modals, g_modalsBefore);
    g_stage = Stage::Done;
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (WhichArm() == Arm::Off || !milestone || std::strcmp(milestone, "joined") != 0) return;
    CW::Stop();   // the count is of the frames between the press and `joined`
    g_joinedMs.store(::GetTickCount64(), std::memory_order_relaxed);
    g_joined.store(true, std::memory_order_release);
}

bool SkipsRebuild() { return WhichArm() == Arm::Red; }

void OnBoot() {
    if (WhichArm() != Arm::Off) coop::dev::presented_frame::Need("cover_watch/join_cover_drill");
}

void OnFrameTail() {
    if (WhichArm() == Arm::Off || g_stage == Stage::Done) return;
    switch (g_stage) {
    case Stage::Dial:
        Dial();
        return;
    case Stage::Pressed:
        // The first tick after the dial: the cover's own tick has run, so the count starts with it due on screen. The
        // frame of the press itself still shows the screen the player pressed on.
        CW::Start(/*endAtMenu=*/false);
        g_stage = Stage::Joining;
        Join();
        return;
    case Stage::Joining:
        Join();
        return;
    case Stage::Lifting:
        Lift();
        return;
    case Stage::Done:
        return;
    }
}

}  // namespace coop::dev::join_cover_drill
