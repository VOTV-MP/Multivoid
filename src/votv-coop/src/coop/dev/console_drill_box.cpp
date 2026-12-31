// coop/dev/console_drill_box.cpp -- the `box` part of console_drill: another player's walk from one console's box into
// the next leaves this machine's terminal alone, and that player's own terminal follows it.
//
// The host names its terminal by the first console, as that console's box does, and slot 1 walks by the director into
// the first console's box and then into the second's.

#include "coop/dev/director/aimed_grab.h"  // CallOnPlayer: a reflected call with no parameter
#include "coop/dev/director/director.h"
#include "coop/dev/sat_console_drill_holds.h"  // DrillPanels: the two consoles every drill picks
#include "coop/interactables/sat_console_box.h"  // Read: the steps in this machine was told of
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "console_drill_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cstdint>
#include <memory>
#include <string>

namespace coop::dev::console_drill::detail::box {
namespace {

namespace BX = coop::sat_console_box;
namespace CD = coop::dev::sat_console_drill;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SC = ue_wrap::sat_console;

constexpr float kReachCm = 50.f;
constexpr int kWalkS = 240;
constexpr uint32_t kShowsFirst = 1, kShowsSecond = 2;  // slot 1's answer; 0: neither console

int g_step = 0;                // HOST
uint32_t g_puppetSteps = 0;    // HOST: the puppets' steps in counted before slot 1 walks
std::wstring g_expected;       // HOST: its terminal's name, by the first console
ue_wrap::CachedObjRef g_first, g_second;  // the two consoles' boxes
std::shared_ptr<DR::BackgroundWalk> g_walk;

// The console's box a player steps into: the panel's updName.
void* BoxOf(void* panel) {
    const int32_t off = panel ? R::FindPropertyOffset(R::ClassOf(panel), L"updName") : -1;
    return off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(panel) + off) : nullptr;
}

bool FindBoxes(void*& firstPanel, void*& secondPanel) {
    if (!CD::DrillPanels(firstPanel, secondPanel)) return false;
    g_first.Set(BoxOf(firstPanel));
    g_second.Set(BoxOf(secondPanel));
    return g_first.Get() && g_second.Get();
}

// The director's stage stands the walker a few metres short of a far console, which takes it out of the box it is in: the
// walk itself is the step into this one.
bool WalkInto(void* boxComponent) {
    ue_wrap::FVector at{};
    if (!E::TryGetComponentLocation(boxComponent, at)) return false;
    g_walk = DR::StartBackgroundWalk(at, kReachCm, kWalkS);
    return true;
}

}  // namespace

void Host(coop::net::Session& s) {
    void* const term = SC::LocalTerminal();
    if (!term) return;
    if (g_step == 0) {
        void* first = nullptr;
        void* second = nullptr;
        if (!FindBoxes(first, second)) return;
        if (!SC::WriteUsed(term, first) || !DR::CallOnPlayer(first, L"con") || !SC::ReadName(term, g_expected) ||
            g_expected.empty())
            return Invalid("the host's terminal could not be named by its console");
        g_puppetSteps = BX::Read().puppetSteps;
        SayTo(s, 1, Word::BoxWalk);
        Enter("slot 1's walk from one console's box into the other's", kWalkStepMs);
        g_step = 1;
        return;
    }
    std::wstring name;
    if (!SC::ReadName(term, name)) return Invalid("the host's terminal did not read");
    if (name != g_expected && !Armed(kRedBox)) {
        Judge(Check::Box, false, "slot 1 stepped up to a console and the host's terminal is named '%ls', not '%ls'",
              name.c_str(), g_expected.c_str());
        return;
    }
    // Judged once the host's own puppet of slot 1 has stepped in and stands in the second box, and slot 1 has said what
    // it reads.
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    uint32_t shows = 0;
    if (BX::Read().puppetSteps == g_puppetSteps || !rp || !rp->valid() ||
        !E::IsOverlappingActor(g_second.Get(), rp->actor()) || !Take(Word::BoxShows, 1, shows))
        return;
    if (!Judge(Check::Box, name == g_expected && shows == kShowsSecond,
               "slot 1 stands at the second console: the host's terminal is named '%ls' (was '%ls'), slot 1's shows %s",
               name.c_str(), g_expected.c_str(),
               shows == kShowsSecond ? "that console" : shows == kShowsFirst ? "the first console" : "neither") ||
        !Close(Check::Box))
        return;
    NextPart();
}

bool Guest(coop::net::Session& s, Word, uint32_t, int& step) {
    void* const me = coop::players::Registry::Get().Local();
    void* const term = SC::LocalTerminal();
    if (!me || !term) return false;
    if (step == 0) {
        void* first = nullptr;
        void* second = nullptr;
        if (FindBoxes(first, second) && WalkInto(g_first.Get())) step = 1;
        return false;
    }
    if (step == 1) {
        if (E::IsOverlappingActor(g_first.Get(), me)) {
            if (E::IsOverlappingActor(g_second.Get(), me)) {
                Stuck(s, "it stands in both consoles' boxes at once");
                return false;
            }
            DR::CancelBackgroundWalk(*g_walk);
            UE_LOGI("[CONSOLE-DRILL] stands in the first box; the second is next");
            step = 2;
        } else if (g_walk->state.load() != 0) {
            Stuck(s, "the walk ended outside the first console's box");
        }
        return false;
    }
    if (step == 2) {   // the second walk starts once the first has let go of the keys
        if (g_walk->state.load() != 0 && WalkInto(g_second.Get())) step = 3;
        return false;
    }
    if (!E::IsOverlappingActor(g_second.Get(), me)) {
        if (g_walk->state.load() != 0) Stuck(s, "the walk ended outside the second console's box");
        return false;
    }
    DR::CancelBackgroundWalk(*g_walk);
    void* first = nullptr;
    void* second = nullptr;
    if (!CD::DrillPanels(first, second)) return false;
    const std::wstring shown = SC::PanelName(SC::ReadUsed(term));
    UE_LOGI("[CONSOLE-DRILL] walked into the second box: %u step(s) in, the last at '%ls'; the terminal shows '%ls'",
            BX::Read().ownSteps, BX::Read().ownPanel.c_str(), shown.c_str());
    Say(s, Word::BoxShows,
        shown == SC::PanelName(second) ? kShowsSecond : shown == SC::PanelName(first) ? kShowsFirst : 0u);
    return true;
}

void Reset() {
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_step = 0;
    g_puppetSteps = 0;
    g_expected.clear();
    g_first.Set(nullptr);
    g_second.Set(nullptr);
}

}  // namespace coop::dev::console_drill::detail::box
