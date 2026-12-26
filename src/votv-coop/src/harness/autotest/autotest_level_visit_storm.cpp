// harness/autotest/autotest_level_visit_storm.cpp -- TEST-ONLY: see level_visit_storm.h.

#include "level_visit_storm.h"

#include "disc_drills.h"  // co-located private header: OnGameThread

#include "coop/dev/church_roll.h"
#include "coop/player/players_registry.h"
#include "coop/world/storm_target.h"
#include "harness/session_runtime.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstdio>
#include <optional>

namespace harness::autotest {

namespace CR = coop::dev::church_roll;
using disc_drill::OnGameThread;

int JudgeStormPick(StormPick want, std::string& why) {
    constexpr int kPicks = 200;  // two players in the pick: one of them left out by chance is 2^-200
    int host = 0, guest = 0, nobody = 0;
    OnGameThread([&] {
        for (int i = 0; i < kPicks; ++i) {
            const std::optional<uint8_t> slot = coop::storm_target::PickSlot(harness::session_runtime::Session());
            if (!slot) ++nobody;
            else if (*slot == coop::players::kPeerIdHost) ++host;
            else ++guest;
        }
    });
    const int wanted = want == StormPick::Host ? host : want == StormPick::Guest ? guest : nobody;
    char text[120];
    std::snprintf(text, sizeof(text), "of %d storm picks the host got %d, a guest %d and nobody %d", kPicks, host, guest,
                  nobody);
    why = text;
    return wanted == kPicks ? 1 : 0;
}

StormRoll RollStorm() {
    StormRoll out;
    OnGameThread([&out] {
        void* const church = CR::Church();
        if (!church) return;
        const int before = CR::CountAnalyzers();
        const uint32_t cancelled = coop::storm_target::DevRollsCancelled();
        out.called = CR::RollInStorm(church);
        const int after = CR::CountAnalyzers();
        out.cancelled = coop::storm_target::DevRollsCancelled() == cancelled + 1;
        out.bore = after > before;
        UE_LOGI("level-visit: the church's roll in a storm: called %d, refused %d, %d analyzer(s) before, %d after",
                out.called ? 1 : 0, out.cancelled ? 1 : 0, before, after);
    });
    return out;
}

}  // namespace harness::autotest
