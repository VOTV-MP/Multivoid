// coop/dev/host_tools_drill_reads.cpp -- see coop/dev/host_tools_drill_shared.h. What the drill's parts read off the window
// and the world: the strip, the open tab, a button's enabled state, the live actors of a class, and a tab's drawn line
// with its picture.

#include "host_tools_drill_shared.h"

#include "coop/cheats/world_cheats.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/native_tabs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstring>
#include <string>

namespace coop::dev::host_tools_drill {

namespace R = ue_wrap::reflection;
namespace W = ui::host_tools::window;

std::string Strip() {
    std::string out;
    for (int i = 0; W::DevStripName(i); ++i) {
        if (i) out += ' ';
        out += W::DevStripName(i);
    }
    return out;
}

std::string Tabs(const char* base) {
    namespace G = coop::permissions::grants;
    namespace LG = coop::session::local_grants;
    const bool has = coop::cheats::world_cheats::Developer() &&
                     (IsHost() || LG::Has(G::Projected::Hud) || LG::Has(G::Projected::Overlay));
    return has ? std::string(base) + " Developer" : std::string(base);
}

std::string CurrentTab() { return W::DevCurrent() ? W::DevCurrent() : "none"; }

void* TabButton(const char* name) {
    for (int i = 0; W::DevStripName(i); ++i)
        if (std::strcmp(W::DevStripName(i), name) == 0) return W::DevStrip().Button(i);
    return nullptr;
}

std::vector<void*> Actors(const wchar_t* className) {
    std::vector<void*> out;
    for (void* o : R::FindObjectsByClass(className))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.push_back(o);
    return out;
}

int Count(const wchar_t* className) { return static_cast<int>(Actors(className).size()); }

bool Enabled(void* button) {
    const auto enabled = ue_wrap::umg::WidgetIsEnabled(button);
    return enabled && *enabled;
}

void Drawn(const char* tab) {
    UE_LOGI("host_tools_drill: DRAWN %s (%s)", tab, RoleName());
    input::Shot(tab, IsHost());
}

void DrawnStep(const char* tab) {
    if (!Await(CurrentTab() == tab, "the %s tab was pressed and '%s' is open", tab, CurrentTab().c_str())) return;
    if (++g.drawn < kDrawnTicks) return;
    Drawn(tab);
    Next();
}

}  // namespace coop::dev::host_tools_drill
