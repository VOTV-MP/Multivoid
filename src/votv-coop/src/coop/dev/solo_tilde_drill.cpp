// coop/dev/solo_tilde_drill.cpp -- see coop/dev/solo_tilde_drill.h.

#include "coop/dev/solo_tilde_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ui/imgui_overlay.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::dev::solo_tilde_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace GW = coop::dev::game_window;

constexpr const char* kTag = "solo-tilde";
// A wait ends INVALID past this, naming what it waited on. It bounds a wait and decides no verdict.
constexpr uint64_t kBoundMs = 60000;

enum class Step { WaitReady, Decide, Done };

std::atomic<bool> g_world{false};   // set by the milestone (any thread); the rest is the game thread's
Step              g_step = Step::WaitReady;
uint64_t          g_stepMs = 0;
ui::imgui_overlay::PlayerListKeyCounts g_base{};

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* why) {
    const auto c = ui::imgui_overlay::PlayerListKeyPresses();
    RV::Say(kTag, o, "%s (the window procedure met %u press(es) of the key and kept %u from the game)", why, c.pressed - g_base.pressed,
            c.taken - g_base.taken);
    GW::PostKeyUp(VK_OEM_3);
    g_step = Step::Done;
}

}  // namespace

bool Armed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::solo_tilde_drill);
    return on;
}

bool RedSwallow() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::solo_tilde_red);
    return on;
}

void OnMilestone(const char* milestone) {
    if (!Armed() || !milestone || std::strcmp(milestone, "solo-world") != 0) return;
    g_world.store(true, std::memory_order_release);
}

void Tick(bool sessionRunning) {
    if (!Armed() || g_step == Step::Done || !g_world.load(std::memory_order_acquire)) return;
    if (sessionRunning) {
        Finish(RV::Outcome::Invalid, "a session started before the verdict");
        return;
    }
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t waited = ::GetTickCount64() - g_stepMs;
    switch (g_step) {
    case Step::WaitReady: {
        // Without the overlay up the press would pass whatever the gate says: not a measurement.
        if (!ui::imgui_overlay::ImguiReady()) {
            if (waited > kBoundMs) Finish(RV::Outcome::Invalid, "the overlay never came up");
            return;
        }
        g_base = ui::imgui_overlay::PlayerListKeyPresses();
        if (!GW::PostKeyDown(VK_OEM_3)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        UE_LOGI("%s: the tilde press is posted (overlay counts before: met %u, kept %u)", kTag, g_base.pressed, g_base.taken);
        Go(Step::Decide);
        return;
    }
    case Step::Decide: {
        const auto c = ui::imgui_overlay::PlayerListKeyPresses();
        if (c.pressed == g_base.pressed) {
            if (waited > kBoundMs) Finish(RV::Outcome::Invalid, "the press never reached the window procedure");
            return;
        }
        if (c.taken != g_base.taken) {
            Finish(RV::Outcome::Fail, "the key was swallowed by the overlay and never reached the game");
            return;
        }
        Finish(RV::Outcome::Pass,
               "the overlay passed the key to the game's window procedure; what the game does with it is the game's");
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::solo_tilde_drill
