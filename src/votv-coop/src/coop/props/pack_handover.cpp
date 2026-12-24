// coop/props/pack_handover.cpp -- see coop/props/pack_handover.h.

#include "coop/props/pack_handover.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the hand-over drill's rows
#include "coop/items/player_inventory_sync.h"
#include "coop/items/player_profile_stream.h"
#include "coop/notice/hint_feed.h"
#include "coop/props/prop_drop_intent.h"

#include "l10n/l10n.h"

#include "ue_wrap/actors/begin_equipment.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coop::props::pack_handover {
namespace {

namespace PST = coop::player_profile_stream;
namespace ci  = ue_wrap::container_inventory;
namespace inv = ue_wrap::inventory;
namespace SR  = ue_wrap::save_record;
using Clock = std::chrono::steady_clock;

constexpr int kFileTries = 3;
constexpr auto kTryAgain = std::chrono::seconds(1);

coop::net::Session* g_session = nullptr;

// Guest: the pack of a hand-over, in memory until it is filed or kept.
struct Held {
    uint32_t serial = 0;
    SR::SaveRecord record;
    int tries = 0;
    Clock::time_point nextTry{};
};
std::optional<Held> g_held;
std::vector<SR::SaveRecord> g_kept;  // packs this world could not take: added to every profile sent
uint32_t g_eid = 0;                  // the prop last asked for, for the log

// One try, on a copy: the contents given a slot of this world's save object, then the pack worn, or else written into
// the inventory list as a join's apply writes one. PlaceNested consumes what it is given, even when it fails.
bool File(SR::SaveRecord r) {
    void* const save = inv::ResolveSaveSlot();
    if (!save) return false;
    if (r.nestedCarried) {
        // [dev] the cannotfile arm.
        static const bool s_fail = coop::config::ResolveFlag(::coop::config_registry::rows::pack_file_fail);
        if (s_fail || !ci::PlaceNested(save, r, SR::ClassLoad::Immediate)) return false;
        r.nestedCarried = false;  // placed: the record writer must not place it a second time
        r.nested.clear();
    }
    bool added = false;
    if (ue_wrap::begin_equipment::GiveRecord(r, added) && added) return true;
    inv::PlayerInventory all;
    if (!inv::ReadAll(all)) return false;
    all.inventory.push_back(std::move(r));
    if (!inv::ApplyToSaveObject(save, all)) return false;
    if (void* const own = ue_wrap::container_view::OwnInventory())
        ci::RederiveShownState(own, ci::InventoryOf(own));  // the names and the volume a raw write leaves behind
    return true;
}

// The news of a hand-over: one pack in the list of the profile it came in. Held from here on; Tick files it.
bool OnNews(uint32_t serial, PST::Arrived& arrived) {
    auto& list = arrived.profile.items.inventory;
    if (g_held || list.size() != 1) return false;
    g_held = Held{serial, std::move(list.front())};
    return true;
}

// Every profile about to be sent; false holds it.
bool CompleteOutgoing(inv::PlayerInventory& items) {
    // [dev] the cannotfile arm's red.
    static const bool s_drop = coop::config::ResolveFlag(::coop::config_registry::rows::pack_file_fail_drop);
    if (!s_drop) items.inventory.insert(items.inventory.end(), g_kept.begin(), g_kept.end());
    return true;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    PST::SetNewsHandler(&OnNews);
    PST::SetOutgoingFn(&CompleteOutgoing);
}

void Tick() {
    if (!g_held) return;
    const Clock::time_point now = Clock::now();
    if (now < g_held->nextTry) return;
    const uint32_t serial = g_held->serial;
    if (File(g_held->record)) {
        UE_LOGI("pack_handover: filed eid=%u serial=%u", g_eid, serial);
        // As for a pack taken natively: taken off with full pockets, it is placed by a drop intent under this key.
        coop::prop_drop_intent::NoteClientKeyedDestroy(g_held->record.key);
    } else if (++g_held->tries < kFileTries) {
        g_held->nextTry = now + kTryAgain;
        return;
    } else {
        UE_LOGW("pack_handover: kept eid=%u serial=%u", g_eid, serial);
        coop::hint_feed::Say(std::string(l10n::T("The backpack will be in your inventory when you join again.")),
                             coop::hint_feed::Kind::Notice);
        g_kept.push_back(std::move(g_held->record));
    }
    g_held.reset();
    PST::Cover(serial);
    coop::player_inventory_sync::SendProfileNow(g_session);
}

void OnDisconnect() {
    g_held.reset();
    g_kept.clear();
    g_eid = 0;
}

}  // namespace coop::props::pack_handover
