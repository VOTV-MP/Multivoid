// coop/dev/own_roll_drill_rows.cpp -- the level rolls the own-roll drill tries on the guest, and the try; see
// own_roll_drill_detail.h.

#include "own_roll_drill_detail.h"

#include "drill_creature_stage.h"  // PlaceAhead: where an instance is stood (src-local)
#include "drill_turns.h"           // the game-thread tasks (src-local)

#include "coop/player/players_registry.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"

namespace coop::dev::own_roll_drill::detail {
namespace {

namespace DS = coop::dev::drill_stage;
namespace SA = coop::spawn_authority;
namespace TU = coop::dev::drill_turns;

// The twelve level rolls. `born` and `born2` are the classes the roll's own body would bear; `later` names where a roll
// this build does not refuse belongs.
struct Roll {
    const char*    tag;  // spawn_authority's
    const wchar_t* cls;
    const wchar_t* fn;
    const wchar_t* born;
    const wchar_t* born2;
    bool           atLoad;  // the guest's own load runs it, so its count is above 0 before any call of the drill's
    const char*    later;
};
constexpr Roll kRolls[] = {
    {"airRuneBox.overlap", kRuneBoxClass,
     L"BndEvt__airRuneBox_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", kRuneClass,
     nullptr, false, nullptr},
    {"waterRuneTrigger.overlap", L"waterRuneTrigger_C",
     L"BndEvt__waterRuneTrigger_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
     L"prop_rune_3_C", nullptr, false, nullptr},
    {"argcSpawn.check", L"argc_spawn_C", L"check", L"prop_argc_C", nullptr, false, nullptr},
    {"argWhSpawn.ReceiveBeginPlay", L"arg_whspawn_C", L"ReceiveBeginPlay", L"prop_argw_C", nullptr, true, nullptr},
    {"xmasTree.spawnGifts", L"prop_xmastree_C", L"spawnGifts", L"prop_xmasgift_C", nullptr, false, nullptr},
    {"xmasTree.fillBoots", L"prop_xmastree_C", L"fillBoots", L"prop_xmasgift_C", L"prop_food_C", false, nullptr},
    {"sugarcaneGrower.ReceiveTick", L"sugarcaneGrower_C", L"ReceiveTick", L"growingPlant_C", nullptr, false, nullptr},
    {"furfurAltarSpawner.ReceiveTick", L"furfurAltarSpawner_C", L"ReceiveTick", L"dirthole_item_C", nullptr, false,
     nullptr},
    {"spooker.launch", L"spooker_C", L"launch", nullptr, nullptr, false, nullptr},  // it bears nothing: it pushes
    {"mannequinTp", nullptr, nullptr, nullptr, nullptr, false, "part B"},
    {"xmasTree.woken", nullptr, nullptr, nullptr, nullptr, false, "part B"},
    {"shrimpEater.eat", nullptr, nullptr, nullptr, nullptr, false, "another stack"},
};

size_t Born(const Roll& r) {
    return (r.born ? Live(r.born).size() : 0) + (r.born2 ? Live(r.born2).size() : 0);
}

void Join(std::string& list, const char* name) { list += (list.empty() ? "" : ", ") + std::string(name); }

// One roll on this guest's game, or its name to `unseen` when what the load refused cannot be told. False when nothing
// could be called. Game thread.
bool Try(const Roll& r, std::string& failed, std::string& unseen) {
    void* const me = coop::players::Registry::Get().Local();
    void* one = First(r.cls);
    const bool stood = !one;
    // Read before an instance is stood: a stood one's own begin play is refused too.
    const bool atLoad = !r.atLoad || SA::RefusalCount(r.tag) > 0;
    if (stood && !atLoad) {
        Join(unseen, r.tag);
        return true;
    }
    if (stood) {
        ue_wrap::FVector at{};
        if (me && DS::PlaceAhead(me, 300.f, at)) one = ue_wrap::item_spawn::Spawn(r.cls, at);
    }
    if (!one) return false;
    const uint64_t refused = SA::RefusalCount(r.tag);
    const size_t born = Born(r);
    if (!CallVerb(one, r.fn)) return false;
    const uint64_t now = SA::RefusalCount(r.tag);
    const size_t after = Born(r);
    UE_LOGI("[OWNROLL-DRILL] %hs: %hs instance, refused %llu -> %llu, born %zu -> %zu", r.tag,
            stood ? "a stood" : "the level's", static_cast<unsigned long long>(refused),
            static_cast<unsigned long long>(now), born, after);
    if (!atLoad || now != refused + 1 || after != born) Join(failed, r.tag);
    if (stood) CallVerb(one, L"K2_DestroyActor");
    return true;
}

}  // namespace

std::string CheckRows() {
    std::string failed, missing, unseen;
    for (const Roll& r : kRolls) {
        if (r.later) {
            UE_LOGI("[OWNROLL-DRILL] %hs is not tried here: %hs", r.tag, r.later);
            continue;
        }
        bool tried = false;
        if (!TU::OnGT([&] { tried = Try(r, failed, unseen); }) || !tried) Join(missing, r.tag);
    }
    if (!failed.empty()) return "FAIL these level rolls were not refused on the guest: " + failed;
    if (!missing.empty()) return "INVALID no instance could be called of: " + missing;
    if (!unseen.empty()) return "INVALID the guest's load refused nothing and its level has no instance of: " + unseen;
    return "ok";
}

}  // namespace coop::dev::own_roll_drill::detail
