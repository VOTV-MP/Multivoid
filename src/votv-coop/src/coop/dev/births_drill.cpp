// coop/dev/births_drill.cpp -- see coop/dev/births_drill.h. The install and the thread; the host's steps are
// births_drill_host.cpp's, the guest's commands births_drill_guest.cpp's, what both do to the world
// births_drill_world.cpp's.

#include "coop/dev/births_drill.h"

#include "births_drill_internal.h"  // what the halves share (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"

#include <string>

namespace coop::dev::births_drill {
namespace {

std::string Row() { return coop::config::ResolveString(coop::config_registry::rows::births_drill); }

// Asked at every pump tick of every session, so the row is read once.
bool Armed() {
    static const bool s_armed = !Row().empty() && Row() != "off";
    return s_armed;
}

}  // namespace

void NoteMirror(const wchar_t* className) {
    if (Armed() && className) detail::NoteMade(className);
}

void Install(coop::net::Session* /*session*/) {
    if (!Armed()) return;
    coop::dev::drill_marker::Enable();
}

DWORD WINAPI Thread(LPVOID) {
    if (!Armed()) return 0;
    const std::string steps = Row();
    drill_turns::Open("births", "births");
    if (harness::autotest::IsClientRole())
        detail::RunGuest();
    else
        detail::RunHost(steps);
    return 0;
}

}  // namespace coop::dev::births_drill
