// coop/commands/commands_cases_spots.cpp -- /save (coop/dev/director/spot_save): a tree without it has no such
// command and one with it does, a guest's line is refused whatever he is granted, the host's empty, long and tabbed
// names are refused, and the live registry holds it only while [dev] spots is on. No case reaches the handler's read
// of the world. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/command_sync.h"
#include "coop/commands/commands_selftest.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/spot_save.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::commands {
namespace {

bool ByDefault(const Caller&, std::string_view, bool defaultGranted) { return defaultGranted; }
bool Everything(const Caller&, std::string_view, bool) { return true; }

bool Answered(const DispatchResult& r, const std::string& line) {
    return r.replies.size() == 1 && r.replies[0] == line;
}

// The live registry is the game thread's, and the selftest is not on it: the run is posted and logs its own line.
void CheckLiveRegistry() {
    ue_wrap::game_thread::Post([] {
        const bool on = coop::config::ResolveFlag(coop::config_registry::rows::spots);
        const bool there = coop::command_sync::Commands().FindRoot("save", nullptr) != nullptr;
        if (there == on) {
            UE_LOGI("commands selftest: /save is %s, as [dev] spots=%d says", there ? "registered" : "absent", on ? 1 : 0);
            return;
        }
        UE_LOGE("commands selftest FAIL: spots: /save is %s with [dev] spots=%d", there ? "registered" : "absent",
                on ? 1 : 0);
    });
}

}  // namespace

void SpotCases(Checker& check) {
    Registry reg;
    check(reg.FindRoot("save", nullptr) == nullptr, "spots: a registry nothing was added to has no /save");
    check(coop::director::spot_save::Register(reg), "spots: /save registers");
    check(reg.FindRoot("save", nullptr) != nullptr, "spots: /save is there once registered");

    const Caller host{0, 0, true};
    const Caller guest{1, 1, false};
    const std::vector<PlayerView> nobody;
    const Policy byDefault{&ByDefault};
    const Policy everything{&Everything};
    const std::string refused = NotGiven("/save");
    // Longer than a name may be, so a guest who got past the host check would still stop before the world is read.
    const std::string longLine = "save " + std::string(61, 'a');

    const DispatchResult plain = Dispatch(reg, guest, "save porch", nobody, byDefault);
    check(!plain.ran && Answered(plain, refused), "spots: a guest is refused");
    check(Answered(Dispatch(reg, guest, longLine, nobody, everything), refused),
          "spots: a guest granted everything is still refused");
    const DispatchResult empty = Dispatch(reg, host, "save   ", nobody, everything);
    check(!empty.ran && Answered(empty, "Usage: /save <name...>"), "spots: an empty name is refused");
    check(Answered(Dispatch(reg, host, longLine, nobody, everything), "That name is too long."),
          "spots: a name over 60 bytes is refused");
    check(Answered(Dispatch(reg, host, "save a\tb", nobody, everything),
                   "A name cannot hold tabs or control characters."),
          "spots: a name with a tab is refused");

    CheckLiveRegistry();
}

}  // namespace coop::commands
