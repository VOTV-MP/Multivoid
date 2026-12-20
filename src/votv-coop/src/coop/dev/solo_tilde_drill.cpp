// coop/dev/solo_tilde_drill.cpp -- see coop/dev/solo_tilde_drill.h.

#include "coop/dev/solo_tilde_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/game_window.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ui/imgui_overlay.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::solo_tilde_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace GW = coop::dev::game_window;

constexpr const char* kTag = "solo-tilde";
// A wait ends INVALID past this, naming what it waited on. It bounds a wait and decides no verdict.
constexpr uint64_t kBoundMs = 60000;

enum class Step { WaitReady, WaitCapture, Decide, Done };

std::atomic<bool> g_world{false};   // set by the milestone (any thread); the rest is the game thread's
Step              g_step = Step::WaitReady;
uint64_t          g_stepMs = 0;
std::atomic<unsigned> g_watched{0};   // the vk the drill has posted; the window filter reads it
std::atomic<uint32_t> g_met{0};
std::atomic<uint32_t> g_kept{0};

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* why) {
    RV::Say(kTag, o, "%s (the window filter met %u press(es) of the key and kept %u from the game)", why,
            g_met.load(std::memory_order_relaxed), g_kept.load(std::memory_order_relaxed));
    g_watched.store(0, std::memory_order_relaxed);
    GW::PostKeyUp(VK_OEM_3);
    g_step = Step::Done;
}

}  // namespace

bool Armed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::solo_tilde_drill);
    return on;
}

bool RedKeep() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::solo_tilde_red);
    return on;
}

unsigned WatchedVk() { return g_watched.load(std::memory_order_relaxed); }
void CountMet() { g_met.fetch_add(1, std::memory_order_relaxed); }
void CountKept() { g_kept.fetch_add(1, std::memory_order_relaxed); }

void OnMilestone(const char* milestone) {
    if (!Armed() || !milestone) return;
    if (std::strcmp(milestone, "solo-world") != 0 && std::strcmp(milestone, "world-ready") != 0) return;
    g_world.store(true, std::memory_order_release);
}

void Tick(coop::net::Session* session) {
    if (!Armed() || g_step == Step::Done || !g_world.load(std::memory_order_acquire)) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t waited = ::GetTickCount64() - g_stepMs;
    switch (g_step) {
    case Step::WaitReady: {
        // Without the overlay up the press would pass whatever the filter says: not a measurement.
        if (!ui::imgui_overlay::ImguiReady()) {
            if (waited > kBoundMs) Finish(RV::Outcome::Invalid, "the overlay never came up");
            return;
        }
        // A client's join owns input until it is over (the loading screen), and the filter keeps a key while a surface of
        // ours captures: the press is posted once the join is idle, as the client drills start.
        if (session && session->role() == coop::net::Role::Client && !coop::dev::command_drill::ClientReady(session)) {
            if (waited > kBoundMs) Finish(RV::Outcome::Invalid, "the client's join did not finish");
            return;
        }
        Go(Step::WaitCapture);
        return;
    }
    case Step::WaitCapture: {
        // Nothing of ours may own input when the key is posted, or the filter keeps it by design.
        const std::string owners = ui::imgui_overlay::CaptureOwners();
        if (owners != "none") {
            if (waited > kBoundMs) {
                char why[160];
                std::snprintf(why, sizeof(why), "input was still captured by %s", owners.c_str());
                Finish(RV::Outcome::Invalid, why);
            }
            return;
        }
        g_watched.store(VK_OEM_3, std::memory_order_relaxed);
        if (!GW::PostKeyDown(VK_OEM_3)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        UE_LOGI("%s: the tilde press is posted", kTag);
        Go(Step::Decide);
        return;
    }
    case Step::Decide: {
        if (g_met.load(std::memory_order_relaxed) == 0) {
            if (waited > kBoundMs) Finish(RV::Outcome::Invalid, "the press never reached the window filter");
            return;
        }
        if (g_kept.load(std::memory_order_relaxed) != 0) {
            Finish(RV::Outcome::Fail, "the key was kept by the overlay and never reached the game");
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
