// coop/dev/rows_drill.cpp -- see coop/dev/rows_drill.h. The thread and the role; the host's steps are
// rows_drill_host.cpp's, the guest's and the third peer's rows_drill_guest.cpp's, the follower step's two halves
// rows_drill_rob.cpp's and rows_drill_follow.cpp's, the gun-thief step's rows_drill_gunthief.cpp's and
// rows_drill_gunthief_guest.cpp's, the murder kerfur's hunt rows_drill_fur_hunt.cpp's and
// rows_drill_fur_hunt_guest.cpp's, its grave's rows_drill_fur_grave.cpp's and rows_drill_fur_grave_guest.cpp's (what
// the kerfur's steps share is rows_drill_fur.cpp's), what they all share rows_drill_reads.cpp's.

#include "coop/dev/rows_drill.h"

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"  // what drill_stage::Frames counts
#include "coop/dev/presented_frame.h"
#include "coop/player/players_registry.h"

#include <algorithm>
#include <string>

namespace coop::dev::rows_drill {
namespace {

constexpr int kThirdSlot = 2;
constexpr int kSlotBoundS = 600;

// The slot this client was given, known once it has joined; -1 when it never was.
int Slot() {
    for (int i = 0; i < kSlotBoundS * 10; ++i) {
        const auto slot = coop::players::Registry::Get().LocalPeerId();
        if (slot != coop::players::kPeerIdUnknown) return slot;
        ::Sleep(100);
    }
    return -1;
}

}  // namespace

void OnBoot() {
    const std::string steps = coop::config::ResolveString(coop::config_registry::rows::rows_drill);
    if (!steps.empty() && steps != "off") coop::dev::presented_frame::Need("frame_gaps/rows_drill");
}

DWORD WINAPI Thread(LPVOID) {
    const std::string steps = coop::config::ResolveString(coop::config_registry::rows::rows_drill);
    if (steps.empty() || steps == "off") return 0;
    drill_turns::Open("rows", "rows");
    drill_turns::OnGT([] { coop::dev::frame_gaps::Start(); });
    if (!harness::autotest::IsClientRole()) {
        detail::RunHost(steps);
        return 0;
    }
    // The joiner's arm has two clients; only the second is the third player, who takes no commands.
    const auto list = drill_turns::Split(steps);
    if (std::find(list.begin(), list.end(), "join") != list.end() && Slot() == kThirdSlot)
        detail::RunThird();
    else
        detail::RunGuest();
    return 0;
}

}  // namespace coop::dev::rows_drill
