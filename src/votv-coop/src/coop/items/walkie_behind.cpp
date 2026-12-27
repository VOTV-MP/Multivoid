// coop/items/walkie_behind.cpp -- see coop/items/walkie_behind.h.

#include "coop/items/walkie_behind.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/walkie_rows.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace coop::walkie_behind {
namespace {

namespace INV = ue_wrap::inventory;
namespace WR  = coop::walkie_rows;

struct Left {
    size_t                           at = 0;   // its place in the inventory as it was taken; the last taken goes back first
    ue_wrap::save_record::SaveRecord rec;
};
std::vector<Left> g_left;

// [dev] walkie_away_drill's reds: "red" and "red_profile".
bool Red(const char* arm) {
    static const std::string s_arm = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_away_drill);
    return s_arm == arm;
}

// One still in the hand: the game did not put it down.
bool TakeFromHand(Left& left) {
    INV::EquipRecord held;
    void* const player = coop::players::Registry::Get().Local();
    if (!player || !INV::ReadHeldRecord(held) || !INV::WriteHeldRecord(INV::EquipRecord{})) return false;
    ue_wrap::engine::CallMainPlayerUpdateHold(player);
    left.at = static_cast<size_t>((std::max)(0, INV::LivePersonalStoreCount()));
    left.rec = std::move(held.data);
    return true;
}

void TakeOut() {
    for (const INV::NamedItem& item : INV::ItemsNamed(WR::Names(), WR::kCount)) {
        Left left;
        const bool taken = item.held ? TakeFromHand(left) : INV::ReadByKey(item.key, left.rec, &left.at) && INV::TakeOutByKey(item.key);
        if (!taken) continue;   // asked again at the next poll
        UE_LOGI("walkie_behind: a walkie-talkie at %.0f%% stays behind, out of the %s", item.charge, item.held ? "hand" : "inventory");
        g_left.push_back(std::move(left));
    }
}

void GiveBack() {
    while (!g_left.empty()) {
        const Left& left = g_left.back();
        ue_wrap::save_record::SaveRecord there;
        const bool has = INV::ReadByKey(left.rec.key, there);   // a world built anew from a save brought it already
        if (!has && !INV::PutIn(left.rec, left.at)) return;
        UE_LOGI("walkie_behind: a walkie-talkie %s", has ? "is in the inventory already" : "is back in the inventory");
        g_left.pop_back();
    }
}

}  // namespace

void Tick(bool dreaming) {
    if (!dreaming) GiveBack();
    else if (WR::Added() && !Red("red")) TakeOut();
}

void AddTo(INV::PlayerInventory& inv) {
    if (Red("red_profile")) return;
    for (auto left = g_left.rbegin(); left != g_left.rend(); ++left)
        inv.inventory.insert(inv.inventory.begin() + static_cast<std::ptrdiff_t>((std::min)(left->at, inv.inventory.size())), left->rec);
}

void OnDisconnect() {
    GiveBack();
    if (!g_left.empty()) UE_LOGI("walkie_behind: %zu left with a world that is gone; its last save has them", g_left.size());
    g_left.clear();
}

}  // namespace coop::walkie_behind
