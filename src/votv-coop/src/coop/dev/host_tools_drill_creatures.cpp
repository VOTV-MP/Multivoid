// coop/dev/host_tools_drill_creatures.cpp -- see coop/dev/host_tools_drill_shared.h. The Creatures tab: one creature
// spawned by the host.

#include "host_tools_drill_shared.h"

#include "ui/host_tools/host_tools_creatures.h"
#include "ui/native_row_list.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"

#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace CR = ui::host_tools::creatures;
namespace P  = ue_wrap::profile;

constexpr const char* kCreature = "kerfurOmega";

}  // namespace

bool CreaturesStep(Step step) {
    switch (step) {
    case Step::PressCreatures:
        if (Press(TabButton("Creatures"), "the Creatures tab")) Next();
        return true;
    case Step::DrawnCreatures: DrawnStep("Creatures"); return true;
    case Step::CreaturePick: {
        auto* const list = CR::DevList();
        const int rank = CR::DevRankOf(kCreature);
        if (!list || rank < 0) return true;
        list->ScrollToRank(rank);
        if (Press(list->ButtonOfRank(rank), "the creature's row")) Next();
        return true;
    }
    case Step::CreaturePicked:
        if (!Await(CR::DevPicked() == kCreature, "the click on the row picked '%s', not '%s'", CR::DevPicked().c_str(),
                   kCreature))
            return true;
        Next();
        return true;
    case Step::CreatureSpawn:
        if (g.sub == 0) {
            g.counted = Count(P::name::NpcClass_KerfurOmega);
            g.sub = 1;
        }
        if (Press(CR::DevSpawnButton(), "the creature's Spawn button")) Next();
        return true;
    case Step::CreatureSpawned:
        if (!AwaitSlow(Count(P::name::NpcClass_KerfurOmega) > g.counted, "Spawn was pressed and %d kerfurs stand, %d before",
                       Count(P::name::NpcClass_KerfurOmega), g.counted))
            return true;
        UE_LOGI("host_tools_drill: host: a %s spawned from the Creatures tab", kCreature);
        Next();
        return true;
    default: return false;
    }
}

}  // namespace coop::dev::host_tools_drill
